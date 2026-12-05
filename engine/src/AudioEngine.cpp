#include "scammixer/AudioEngine.h"
#include "scammixer/AsioBackend.h"
#include "scammixer/WasapiBackend.h"

#include <windows.h>
#include <mmsystem.h>
#include <timeapi.h>
#include <avrt.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace scammixer {

AudioEngine::AudioEngine() {
    deviceManager_.Initialize();
    deviceManager_.SetOnDeviceChangeCallback([this]() {
        if (config_.autoDetectDevices) {
            reconnectRequested_.store(true, std::memory_order_release);
        }
    });
    telemetryPub_.Open();
}

AudioEngine::~AudioEngine() {
    Stop();
    virtualBridge_.Stop();
    telemetryPub_.Close();
    deviceManager_.Shutdown();
}

std::unique_ptr<IAudioEndpointStream> AudioEngine::CreateBackendStream(AudioBackendMode mode) {
    if (mode == AudioBackendMode::Asio) {
        return std::make_unique<AsioEndpointStream>();
    }
    return std::make_unique<WasapiEndpointStream>();
}

bool AudioEngine::Start(const SmEngineConfig& config) {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (running_.load(std::memory_order_relaxed)) {
        Stop();
    }

    config_ = config;
    if (config_.sampleRate == 0) config_.sampleRate = 48000;

    const auto preset = static_cast<LatencyPreset>(config_.latencyPreset);
    const uint32_t blockFrames = (config_.customBufferFrames > 0)
        ? std::clamp<uint32_t>(config_.customBufferFrames, 32, kMaxBlockFrames)
        : TargetFramesForPreset(preset, config_.sampleRate);

    mixer_.Configure(config_.sampleRate, blockFrames);

    // Keep the virtual UAC1 USB Audio bridge attached across settings changes so
    // Windows/Spotify/Discord/OBS never lose "Lautsprecher/Mikrofon (ScamMixer)".
    virtualBridge_.Start(&mixer_, config_.sampleRate);

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        mixer_.SetInputEnabled(i, config_.inputs[i].enabled != 0);
        mixer_.SetInputGainDb(i, config_.inputs[i].gainDb);
        mixer_.SetInputMute(i, config_.inputs[i].muted != 0);
        mixer_.SetInputSolo(i, config_.inputs[i].solo != 0);
        mixer_.SetInputRouting(i, kHwOutputIndex, config_.inputs[i].routeToHw != 0);
        mixer_.SetInputRouting(i, kVirtualOutputIndex, config_.inputs[i].routeToVirtual != 0);
    }
    for (uint32_t o = 0; o < kTotalOutputs; ++o) {
        mixer_.SetOutputEnabled(o, config_.outputs[o].enabled != 0);
        mixer_.SetOutputGainDb(o, config_.outputs[o].gainDb);
        mixer_.SetOutputMute(o, config_.outputs[o].muted != 0);
    }

    if (deviceManager_.GetDevicesSnapshot().empty()) {
        deviceManager_.Refresh();
    }
    mixer_.SetInputStartupPrimeFrames(
        std::max<size_t>(static_cast<size_t>(blockFrames) * 2, (static_cast<size_t>(config_.sampleRate) * 12) / 1000));
    mixer_.PrefillOutputSilence();
    OpenConfiguredStreams();

    running_.store(true, std::memory_order_release);
    hasPublishedSnap_ = false;
    mixerThread_ = std::thread(&AudioEngine::MixerThreadLoop, this);
    watchdogThread_ = std::thread(&AudioEngine::WatchdogThreadLoop, this);
    return true;
}

void AudioEngine::Stop() {
    {
        std::lock_guard<std::mutex> wLock(watchdogMutex_);
        running_.store(false, std::memory_order_release);
    }
    watchdogCv_.notify_all();
    if (mixerThread_.joinable()) {
        mixerThread_.join();
    }
    if (watchdogThread_.joinable()) {
        watchdogThread_.join();
    }
    CloseAllStreams();
    hasPublishedSnap_ = false;
    PublishTelemetry(0.0);
}

bool AudioEngine::ApplyConfig(const SmEngineConfig& config) {
    return Start(config);
}

void AudioEngine::OpenConfiguredStreams() {
    CloseAllStreams();
    const uint32_t rate = mixer_.SampleRate();
    const uint32_t blockFrames = mixer_.BlockFrames();

    // Inputs 0..2 = Hardware Inputs, Input 3 = Virtual "ScamMixer Input"
    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        if (config_.inputs[i].enabled == 0) {
            continue;
        }
        std::wstring devId = config_.inputs[i].deviceId;
        bool isLoopback = false;
        auto mode = static_cast<AudioBackendMode>(config_.inputs[i].backendMode);

        if (i == kVirtualInputIndex) {
            if (devId.empty() && virtualBridge_.IsDriverAvailable()) {
                // VirtualAudioBridge delivers "Lautsprecher (ScamMixer)" PCM directly into MixerCore slot 3.
                continue;
            }
            if (devId.empty()) {
                devId = deviceManager_.FindVirtualInputDeviceId();
            }
            isLoopback = true;
            mode = AudioBackendMode::WasapiShared;
        } else if (devId.rfind(L"ASIO::", 0) == 0) {
            mode = AudioBackendMode::Asio;
        }

        if (devId.empty()) {
            continue;
        }

        EndpointOpenParams p{};
        p.deviceId = devId;
        p.direction = EndpointDirection::Capture;
        p.mode = mode;
        p.targetSampleRate = rate;
        p.targetBufferFrames = blockFrames;
        p.channelSlot = i;
        p.isLoopbackCapture = isLoopback;

        auto stream = CreateBackendStream(mode);
        if (stream->Open(p, &mixer_) && stream->Start()) {
            inputStreams_[i] = std::move(stream);
        } else {
            inputStreams_[i] = std::move(stream); // Keep object so telemetry reflects Disconnected/Error
        }
    }

    // Output 0 = Hardware Output, Output 1 = Virtual "ScamMixer Out" (renders to Virtual Output Sink)
    for (uint32_t o = 0; o < kTotalOutputs; ++o) {
        if (config_.outputs[o].enabled == 0) {
            continue;
        }
        std::wstring devId = config_.outputs[o].deviceId;
        auto mode = static_cast<AudioBackendMode>(config_.outputs[o].backendMode);

        if (o == kVirtualOutputIndex) {
            if (devId.empty() && virtualBridge_.IsDriverAvailable()) {
                // VirtualAudioBridge streams MixerCore virtual output 1 directly to "Mikrofon (ScamMixer)".
                continue;
            }
            if (devId.empty()) {
                devId = deviceManager_.FindVirtualOutputRenderSinkId();
            }
            mode = AudioBackendMode::WasapiShared;
        } else if (devId.rfind(L"ASIO::", 0) == 0) {
            mode = AudioBackendMode::Asio;
        }

        if (devId.empty()) {
            continue;
        }

        EndpointOpenParams p{};
        p.deviceId = devId;
        p.direction = EndpointDirection::Render;
        p.mode = mode;
        p.targetSampleRate = rate;
        p.targetBufferFrames = blockFrames;
        p.channelSlot = o;
        p.isLoopbackCapture = false;

        auto stream = CreateBackendStream(mode);
        if (stream->Open(p, &mixer_)) {
            stream->Start();
        }
        outputStreams_[o] = std::move(stream);
    }
}

void AudioEngine::CloseAllStreams() {
    for (auto& s : inputStreams_) {
        if (s) {
            s->Close();
            s.reset();
        }
    }
    for (auto& s : outputStreams_) {
        if (s) {
            s->Close();
            s.reset();
        }
    }
}

void AudioEngine::SetInputEnabled(uint32_t index, bool enabled) noexcept {
    if (index < kTotalInputs) {
        config_.inputs[index].enabled = enabled ? 1 : 0;
        mixer_.SetInputEnabled(index, enabled);
        reconnectRequested_.store(true, std::memory_order_release);
        watchdogCv_.notify_all();
    }
}

void AudioEngine::SetInputGainDb(uint32_t index, float gainDb) noexcept {
    if (index < kTotalInputs) {
        config_.inputs[index].gainDb = gainDb;
        mixer_.SetInputGainDb(index, gainDb);
    }
}

void AudioEngine::SetInputMute(uint32_t index, bool muted) noexcept {
    if (index < kTotalInputs) {
        config_.inputs[index].muted = muted ? 1 : 0;
        mixer_.SetInputMute(index, muted);
    }
}

void AudioEngine::SetInputSolo(uint32_t index, bool solo) noexcept {
    if (index < kTotalInputs) {
        config_.inputs[index].solo = solo ? 1 : 0;
        mixer_.SetInputSolo(index, solo);
    }
}

void AudioEngine::SetInputRouting(uint32_t index, uint32_t outputIndex, bool enabled) noexcept {
    if (index < kTotalInputs && outputIndex < kTotalOutputs) {
        if (outputIndex == kHwOutputIndex) {
            config_.inputs[index].routeToHw = enabled ? 1 : 0;
        } else {
            config_.inputs[index].routeToVirtual = enabled ? 1 : 0;
        }
        mixer_.SetInputRouting(index, outputIndex, enabled);
    }
}

void AudioEngine::SetOutputEnabled(uint32_t index, bool enabled) noexcept {
    if (index < kTotalOutputs) {
        config_.outputs[index].enabled = enabled ? 1 : 0;
        mixer_.SetOutputEnabled(index, enabled);
        reconnectRequested_.store(true, std::memory_order_release);
        watchdogCv_.notify_all();
    }
}

void AudioEngine::SetOutputGainDb(uint32_t index, float gainDb) noexcept {
    if (index < kTotalOutputs) {
        config_.outputs[index].gainDb = gainDb;
        mixer_.SetOutputGainDb(index, gainDb);
    }
}

void AudioEngine::SetOutputMute(uint32_t index, bool muted) noexcept {
    if (index < kTotalOutputs) {
        config_.outputs[index].muted = muted ? 1 : 0;
        mixer_.SetOutputMute(index, muted);
    }
}

uint32_t AudioEngine::GetDevices(SmDeviceInfo* outDevices, uint32_t maxCount) {
    const auto devs = deviceManager_.GetDevicesSnapshot();
    const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(devs.size()), maxCount);
    for (uint32_t i = 0; i < count; ++i) {
        SmDeviceInfo& dst = outDevices[i];
        std::memset(&dst, 0, sizeof(SmDeviceInfo));
        wcsncpy_s(dst.id, SCAMMIXER_C_DEVICE_ID_LEN, devs[i].id.c_str(), _TRUNCATE);
        wcsncpy_s(dst.name, SCAMMIXER_C_DEVICE_NAME_LEN, devs[i].name.c_str(), _TRUNCATE);
        dst.direction = static_cast<uint32_t>(devs[i].direction);
        dst.backendMode = static_cast<uint32_t>(devs[i].preferredMode);
        dst.defaultSampleRate = devs[i].defaultSampleRate;
        dst.channels = devs[i].channels;
        dst.isDefault = devs[i].isDefault ? 1 : 0;
        dst.isVirtualScamMixer = (devs[i].isVirtualScamMixer || devs[i].isVirtualOutRenderSink) ? 1 : 0;
    }
    return static_cast<uint32_t>(devs.size());
}

void AudioEngine::RefreshDevices() {
    deviceManager_.Refresh();
}

uint64_t AudioEngine::GetDeviceChangeCounter() const noexcept {
    return deviceManager_.ChangeCounter();
}

bool AudioEngine::ReadTelemetry(SmTelemetrySnapshot& outSnapshot) const noexcept {
    return telemetryPub_.ReadLatest(outSnapshot);
}

void AudioEngine::MixerThreadLoop() {
    dsp::EnableAudioThreadDenormalFlush();
    timeBeginPeriod(1);

    DWORD taskIdx = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
    if (hMmcss) {
        AvSetMmThreadPriority(hMmcss, AVRT_PRIORITY_CRITICAL);
    }

    HANDLE hTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!hTimer) {
        hTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    const double qpcFreq = static_cast<double>(freq.QuadPart);

    const uint32_t blockFrames = mixer_.BlockFrames();
    const uint32_t rate = mixer_.SampleRate();
    const double periodSeconds = static_cast<double>(blockFrames) / static_cast<double>(rate);
    const LONGLONG periodTicks = std::max<LONGLONG>(
        1,
        static_cast<LONGLONG>(std::llround(qpcFreq * periodSeconds)));

    LARGE_INTEGER tStart{}, tEnd{};
    QueryPerformanceCounter(&tStart);
    LONGLONG nextTick = tStart.QuadPart + periodTicks;

    double smoothedCpu = 0.0;
    uint32_t telemetryCounter = 0;
    const uint32_t telemetryDivider = std::max<uint32_t>(
        1,
        static_cast<uint32_t>(std::lround((1.0 / 30.0) / periodSeconds)));

    while (running_.load(std::memory_order_acquire)) {
        QueryPerformanceCounter(&tStart);
        const LONGLONG remainingTicks = nextTick - tStart.QuadPart;
        if (remainingTicks > 0) {
            const LONGLONG remaining100Ns = std::max<LONGLONG>(
                1,
                static_cast<LONGLONG>((static_cast<double>(remainingTicks) * 10000000.0) / qpcFreq));
            if (hTimer) {
                LARGE_INTEGER due{};
                due.QuadPart = -remaining100Ns;
                if (SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(hTimer, 50);
                } else {
                    std::this_thread::sleep_for(std::chrono::nanoseconds(remaining100Ns * 100));
                }
            } else {
                std::this_thread::sleep_for(std::chrono::nanoseconds(remaining100Ns * 100));
            }
        }

        if (!running_.load(std::memory_order_acquire)) {
            break;
        }

        QueryPerformanceCounter(&tStart);
        mixer_.ProcessBlock(blockFrames);
        QueryPerformanceCounter(&tEnd);

        nextTick += periodTicks;
        if (tEnd.QuadPart - nextTick > periodTicks * 4) {
            nextTick = tEnd.QuadPart + periodTicks;
        }

        const double execSec = static_cast<double>(tEnd.QuadPart - tStart.QuadPart) / qpcFreq;
        const double instantCpu = (execSec / periodSeconds) * 100.0;
        smoothedCpu = smoothedCpu * 0.9 + instantCpu * 0.1;

        // Publish shared-memory telemetry at ~30 Hz (matches UI meter cadence)
        if (++telemetryCounter >= telemetryDivider) {
            telemetryCounter = 0;
            PublishTelemetry(smoothedCpu);
        }
    }

    if (hTimer) {
        CloseHandle(hTimer);
    }
    if (hMmcss) {
        AvRevertMmThreadCharacteristics(hMmcss);
    }
    timeEndPeriod(1);
}

void AudioEngine::WatchdogThreadLoop() {
    while (running_.load(std::memory_order_acquire)) {
        {
            std::unique_lock<std::mutex> wLock(watchdogMutex_);
            watchdogCv_.wait_for(wLock, std::chrono::milliseconds(500), [&]() {
                return !running_.load(std::memory_order_acquire) ||
                       reconnectRequested_.load(std::memory_order_acquire);
            });
        }
        if (!running_.load(std::memory_order_acquire)) {
            break;
        }

        bool needRecover = reconnectRequested_.exchange(false, std::memory_order_acq_rel);
        for (const auto& s : inputStreams_) {
            if (s && s->NeedsReconnect()) {
                needRecover = true;
            }
        }
        for (const auto& s : outputStreams_) {
            if (s && s->NeedsReconnect()) {
                needRecover = true;
            }
        }

        if (needRecover) {
            std::lock_guard<std::mutex> lock(lifecycleMutex_);
            if (running_.load(std::memory_order_acquire)) {
                deviceManager_.Refresh();
                OpenConfiguredStreams();
            }
        }
    }
}

void AudioEngine::PublishTelemetry(double cpuLoadPercent) noexcept {
    SmTelemetrySnapshot snap{};
    snap.version = kTelemetryVersion;
    snap.engineRunning = running_.load(std::memory_order_relaxed) ? 1 : 0;
    snap.masterSampleRate = mixer_.SampleRate();
    snap.configuredBufferFrames = mixer_.BlockFrames();
    snap.latencyPreset = config_.latencyPreset;
    snap.xrunCount = mixer_.Telemetry().xrunCount.load(std::memory_order_relaxed);
    snap.cpuLoadPercent = cpuLoadPercent;

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        const auto& m = mixer_.Telemetry().inputMeters[i];
        snap.inputs[i].peakLeft = m.peakLeft;
        snap.inputs[i].peakRight = m.peakRight;
        snap.inputs[i].rmsLeft = m.rmsLeft;
        snap.inputs[i].rmsRight = m.rmsRight;
        snap.inputs[i].clipped = m.clipped ? 1 : 0;
        snap.inputs[i].backendMode = config_.inputs[i].backendMode;

        if (inputStreams_[i]) {
            const auto info = inputStreams_[i]->GetRuntimeInfo();
            snap.inputs[i].connectionState = static_cast<uint32_t>(info.state);
            snap.inputs[i].actualSampleRate = info.actualSampleRate;
            snap.inputs[i].actualChannels = info.actualChannels;
            snap.inputs[i].bufferFrames = info.bufferFrames;
            snap.inputs[i].latencyMs = info.latencyMs;
        } else if (i == kVirtualInputIndex && config_.inputs[i].enabled != 0 && virtualBridge_.IsAttached()) {
            snap.inputs[i].connectionState = static_cast<uint32_t>(DeviceConnectionState::Connected);
            snap.inputs[i].actualSampleRate = uac1::kSampleRate;
            snap.inputs[i].actualChannels = uac1::kChannels;
            snap.inputs[i].bufferFrames = 480;
            snap.inputs[i].latencyMs = 10.0f;
        } else {
            snap.inputs[i].connectionState = static_cast<uint32_t>(
                (config_.inputs[i].enabled && config_.inputs[i].deviceId[0] != L'\0')
                    ? DeviceConnectionState::Disconnected
                    : DeviceConnectionState::Unassigned);
        }
    }

    for (uint32_t o = 0; o < kTotalOutputs; ++o) {
        const auto& m = mixer_.Telemetry().outputMeters[o];
        snap.outputs[o].peakLeft = m.peakLeft;
        snap.outputs[o].peakRight = m.peakRight;
        snap.outputs[o].rmsLeft = m.rmsLeft;
        snap.outputs[o].rmsRight = m.rmsRight;
        snap.outputs[o].clipped = m.clipped ? 1 : 0;
        snap.outputs[o].backendMode = config_.outputs[o].backendMode;

        if (outputStreams_[o]) {
            const auto info = outputStreams_[o]->GetRuntimeInfo();
            snap.outputs[o].connectionState = static_cast<uint32_t>(info.state);
            snap.outputs[o].actualSampleRate = info.actualSampleRate;
            snap.outputs[o].actualChannels = info.actualChannels;
            snap.outputs[o].bufferFrames = info.bufferFrames;
            snap.outputs[o].latencyMs = info.latencyMs;
        } else if (o == kVirtualOutputIndex && config_.outputs[o].enabled != 0 && virtualBridge_.IsAttached()) {
            snap.outputs[o].connectionState = static_cast<uint32_t>(DeviceConnectionState::Connected);
            snap.outputs[o].actualSampleRate = uac1::kSampleRate;
            snap.outputs[o].actualChannels = uac1::kChannels;
            snap.outputs[o].bufferFrames = 480;
            snap.outputs[o].latencyMs = 10.0f;
        } else {
            snap.outputs[o].connectionState = static_cast<uint32_t>(
                config_.outputs[o].enabled
                    ? DeviceConnectionState::Disconnected
                    : DeviceConnectionState::Unassigned);
        }
    }

    if (hasPublishedSnap_ &&
        snap.engineRunning == lastPublishedSnap_.engineRunning &&
        snap.masterSampleRate == lastPublishedSnap_.masterSampleRate &&
        snap.configuredBufferFrames == lastPublishedSnap_.configuredBufferFrames &&
        snap.latencyPreset == lastPublishedSnap_.latencyPreset &&
        snap.xrunCount == lastPublishedSnap_.xrunCount) {
        bool idleUnchanged = true;
        auto checkCh = [&](const SmChannelTelemetry& cur, const SmChannelTelemetry& prev) {
            if (cur.peakLeft > 0.0f || cur.peakRight > 0.0f || cur.clipped != 0 ||
                prev.peakLeft > 0.0f || prev.peakRight > 0.0f || prev.clipped != 0 ||
                cur.connectionState != prev.connectionState ||
                cur.actualSampleRate != prev.actualSampleRate ||
                cur.actualChannels != prev.actualChannels ||
                cur.bufferFrames != prev.bufferFrames ||
                cur.backendMode != prev.backendMode) {
                idleUnchanged = false;
            }
        };
        for (uint32_t i = 0; i < kTotalInputs && idleUnchanged; ++i) {
            checkCh(snap.inputs[i], lastPublishedSnap_.inputs[i]);
        }
        for (uint32_t o = 0; o < kTotalOutputs && idleUnchanged; ++o) {
            checkCh(snap.outputs[o], lastPublishedSnap_.outputs[o]);
        }
        if (idleUnchanged) {
            return;
        }
    }

    telemetryPub_.Publish(snap);
    lastPublishedSnap_ = snap;
    hasPublishedSnap_ = true;
}

} // namespace scammixer
