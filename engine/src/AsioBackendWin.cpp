#include "scammixer/AsioBackend.h"
#include "scammixer/DspUtils.h"
#include "scammixer/MixerCore.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace scammixer {

namespace {

// Clean-room COM interface matching Windows ASIO in-process COM server binary ABI
struct AsioBufferInfo {
    long isInput;
    long channelNum;
    void* buffers[2];
};

struct AsioChannelInfo {
    long channel;
    long isInput;
    long isActive;
    long channelGroup;
    long type;
    char name[32];
};

struct AsioTime;

struct AsioCallbacks {
    void (*bufferSwitch)(long doubleBufferIndex, long directProcess);
    void (*sampleRateDidChange)(double sRate);
    long (*asioMessage)(long selector, long value, void* message, double* opt);
    AsioTime* (*bufferSwitchTimeInfo)(AsioTime* params, long doubleBufferIndex, long directProcess);
};

// Standard IASIO COM vtable layout
struct IASIO : public IUnknown {
    virtual long init(void* sysHandle) = 0;
    virtual void getDriverName(char* name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char* string) = 0;
    virtual long start() = 0;
    virtual long stop() = 0;
    virtual long getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual long getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual long getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual long canSampleRate(double sampleRate) = 0;
    virtual long getSampleRate(double* sampleRate) = 0;
    virtual long setSampleRate(double sampleRate) = 0;
    virtual long getClockSources(void* clocks, long* numSources) = 0;
    virtual long setClockSource(long reference) = 0;
    virtual long getSamplePosition(void* sPos, void* tStamp) = 0;
    virtual long getChannelInfo(AsioChannelInfo* info) = 0;
    virtual long createBuffers(AsioBufferInfo* bufferInfos, long numChannels, long bufferSize, AsioCallbacks* callbacks) = 0;
    virtual long disposeBuffers() = 0;
    virtual long controlPanel() = 0;
    virtual long future(long selector, void* opt) = 0;
    virtual long outputReady() = 0;
};

constexpr long kAsioStInt16Lsb = 16;
constexpr long kAsioStInt24Lsb = 17;
constexpr long kAsioStInt32Lsb = 18;
constexpr long kAsioStFloat32Lsb = 19;

AsioEndpointStream* g_activeAsioStream = nullptr;

void AsioCbBufferSwitch(long doubleBufferIndex, long) {
    if (g_activeAsioStream) {
        g_activeAsioStream->OnBufferSwitch(doubleBufferIndex);
    }
}

void AsioCbSampleRateChanged(double sRate) {
    if (g_activeAsioStream) {
        g_activeAsioStream->OnSampleRateChanged(sRate);
    }
}

long AsioCbMessage(long selector, long value, void*, double*) {
    // kAsioSelectorSupported = 1, kAsioResetRequest = 3, kAsioBufferSizeChange = 4, kAsioResyncRequest = 5
    if (selector == 1) {
        return (value == 1 || value == 2 || value == 3 || value == 4 || value == 5 || value == 7) ? 1 : 0;
    }
    if (selector == 3 || selector == 4 || selector == 5) {
        if (g_activeAsioStream) {
            g_activeAsioStream->OnResetRequest();
        }
        return 1;
    }
    return 0;
}

AsioTime* AsioCbBufferSwitchTimeInfo(AsioTime* params, long doubleBufferIndex, long directProcess) {
    AsioCbBufferSwitch(doubleBufferIndex, directProcess);
    return params;
}

AsioCallbacks g_asioCallbacks{
    &AsioCbBufferSwitch,
    &AsioCbSampleRateChanged,
    &AsioCbMessage,
    &AsioCbBufferSwitchTimeInfo
};

float ReadAsioSample(const void* buf, size_t idx, long sampleType) noexcept {
    if (!buf) return 0.0f;
    switch (sampleType) {
        case kAsioStFloat32Lsb:
            return static_cast<const float*>(buf)[idx];
        case kAsioStInt32Lsb:
            return static_cast<float>(static_cast<const int32_t*>(buf)[idx]) / 2147483648.0f;
        case kAsioStInt16Lsb:
            return static_cast<float>(static_cast<const int16_t*>(buf)[idx]) / 32768.0f;
        case kAsioStInt24Lsb: {
            const auto* b = static_cast<const uint8_t*>(buf) + idx * 3;
            const int32_t v = (static_cast<int32_t>(b[0]) << 8) |
                              (static_cast<int32_t>(b[1]) << 16) |
                              (static_cast<int32_t>(static_cast<int8_t>(b[2])) << 24);
            return static_cast<float>(v >> 8) / 8388608.0f;
        }
        default:
            return 0.0f;
    }
}

void WriteAsioSample(void* buf, size_t idx, float sample, long sampleType) noexcept {
    if (!buf) return;
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    switch (sampleType) {
        case kAsioStFloat32Lsb:
            static_cast<float*>(buf)[idx] = clamped;
            break;
        case kAsioStInt32Lsb:
            static_cast<int32_t*>(buf)[idx] = static_cast<int32_t>(static_cast<double>(clamped) * 2147483647.0);
            break;
        case kAsioStInt16Lsb:
            static_cast<int16_t*>(buf)[idx] = static_cast<int16_t>(std::lrintf(clamped * 32767.0f));
            break;
        case kAsioStInt24Lsb: {
            const int32_t v = static_cast<int32_t>(std::lrintf(clamped * 8388607.0f));
            auto* b = static_cast<uint8_t*>(buf) + idx * 3;
            b[0] = static_cast<uint8_t>(v & 0xFF);
            b[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
            b[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            break;
        }
        default:
            break;
    }
}

} // namespace

AsioEndpointStream::~AsioEndpointStream() {
    Close();
}

bool AsioEndpointStream::Open(const EndpointOpenParams& params, MixerCore* mixer) {
    Close();
    params_ = params;
    mixer_ = mixer;
    needsReconnect_.store(false, std::memory_order_relaxed);

    if (!mixer_ || params_.deviceId.rfind(L"ASIO::", 0) != 0) {
        state_.store(DeviceConnectionState::Unassigned, std::memory_order_relaxed);
        return false;
    }
    if (g_activeAsioStream != nullptr && g_activeAsioStream != this) {
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    const std::wstring clsidStr = params_.deviceId.substr(6);
    CLSID clsid{};
    if (FAILED(CLSIDFromString(clsidStr.c_str(), &clsid))) {
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comOwned_ = (hrCom == S_OK || hrCom == S_FALSE);

    IASIO* driver = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&driver))) || !driver) {
        Close();
        state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
        return false;
    }
    asioDriver_ = driver;

    if (!driver->init(GetDesktopWindow())) {
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    long inCh = 0, outCh = 0;
    driver->getChannels(&inCh, &outCh);
    const bool isInput = (params_.direction == EndpointDirection::Capture);
    const long availableCh = isInput ? inCh : outCh;
    if (availableCh <= 0) {
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    channels_ = (availableCh >= 2) ? 2 : 1;

    if (driver->canSampleRate(static_cast<double>(params_.targetSampleRate)) == 0) {
        driver->setSampleRate(static_cast<double>(params_.targetSampleRate));
    }
    double actualRate = 48000.0;
    driver->getSampleRate(&actualRate);
    sampleRate_ = static_cast<uint32_t>(std::lrint(actualRate));

    long minSz = 0, maxSz = 0, prefSz = 256, gran = 0;
    driver->getBufferSize(&minSz, &maxSz, &prefSz, &gran);
    bufferFrames_ = static_cast<uint32_t>(std::clamp<long>(params_.targetBufferFrames, minSz, maxSz));

    AsioChannelInfo chInfo{};
    chInfo.channel = 0;
    chInfo.isInput = isInput ? 1 : 0;
    driver->getChannelInfo(&chInfo);
    sampleType_ = chInfo.type;

    std::vector<AsioBufferInfo> rawBufs(channels_);
    for (uint32_t c = 0; c < channels_; ++c) {
        rawBufs[c].isInput = isInput ? 1 : 0;
        rawBufs[c].channelNum = static_cast<long>(c);
        rawBufs[c].buffers[0] = nullptr;
        rawBufs[c].buffers[1] = nullptr;
    }

    g_activeAsioStream = this;
    if (driver->createBuffers(rawBufs.data(), static_cast<long>(channels_), static_cast<long>(bufferFrames_), &g_asioCallbacks) != 0) {
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    channelBuffers_.resize(channels_);
    for (uint32_t c = 0; c < channels_; ++c) {
        channelBuffers_[c].isInput = rawBufs[c].isInput;
        channelBuffers_[c].channelNum = rawBufs[c].channelNum;
        channelBuffers_[c].buffers[0] = rawBufs[c].buffers[0];
        channelBuffers_[c].buffers[1] = rawBufs[c].buffers[1];
    }

    long inLat = 0, outLat = 0;
    driver->getLatencies(&inLat, &outLat);
    const long relevantLat = isInput ? inLat : outLat;
    latencyMs_ = (static_cast<double>(relevantLat) * 1000.0) / std::max<uint32_t>(1, sampleRate_);

    const size_t maxFrames = std::max<size_t>(bufferFrames_ * 2, kMaxBlockFrames);
    stereoScratch_.assign(maxFrames * 2, 0.0f);
    resampledScratch_.assign(maxFrames * 4, 0.0f);
    if (isInput) {
        resampler_.Configure(sampleRate_, mixer_->SampleRate(), maxFrames);
    } else {
        resampler_.Configure(mixer_->SampleRate(), sampleRate_, maxFrames);
    }

    state_.store(DeviceConnectionState::Connected, std::memory_order_relaxed);
    return true;
}

bool AsioEndpointStream::Start() {
    auto* driver = static_cast<IASIO*>(asioDriver_);
    if (!driver) return false;
    running_.store(true, std::memory_order_release);
    if (driver->start() != 0) {
        running_.store(false, std::memory_order_release);
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }
    return true;
}

void AsioEndpointStream::Stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (asioDriver_) {
        static_cast<IASIO*>(asioDriver_)->stop();
    }
}

void AsioEndpointStream::Close() {
    Stop();
    if (asioDriver_) {
        auto* driver = static_cast<IASIO*>(asioDriver_);
        driver->disposeBuffers();
        driver->Release();
        asioDriver_ = nullptr;
    }
    if (g_activeAsioStream == this) {
        g_activeAsioStream = nullptr;
    }
    channelBuffers_.clear();
    if (comOwned_) {
        CoUninitialize();
        comOwned_ = false;
    }
    state_.store(DeviceConnectionState::Unassigned, std::memory_order_relaxed);
}

EndpointRuntimeInfo AsioEndpointStream::GetRuntimeInfo() const noexcept {
    EndpointRuntimeInfo info{};
    info.state = state_.load(std::memory_order_relaxed);
    info.actualSampleRate = sampleRate_;
    info.actualChannels = channels_;
    info.bufferFrames = bufferFrames_;
    info.latencyMs = latencyMs_;
    return info;
}

bool AsioEndpointStream::NeedsReconnect() const noexcept {
    return needsReconnect_.load(std::memory_order_acquire);
}

void AsioEndpointStream::OnBufferSwitch(long doubleBufferIndex) noexcept {
    thread_local bool denormalsConfigured = false;
    if (!denormalsConfigured) {
        dsp::EnableAudioThreadDenormalFlush();
        denormalsConfigured = true;
    }
    if (!running_.load(std::memory_order_acquire) || !mixer_ || channelBuffers_.empty()) {
        return;
    }
    const long bufIdx = (doubleBufferIndex != 0) ? 1 : 0;
    const size_t frames = std::min<size_t>(bufferFrames_, stereoScratch_.size() / 2);

    if (params_.direction == EndpointDirection::Capture) {
        const void* bufL = channelBuffers_[0].buffers[bufIdx];
        const void* bufR = (channels_ > 1) ? channelBuffers_[1].buffers[bufIdx] : bufL;
        for (size_t f = 0; f < frames; ++f) {
            stereoScratch_[f * 2] = ReadAsioSample(bufL, f, sampleType_);
            stereoScratch_[f * 2 + 1] = ReadAsioSample(bufR, f, sampleType_);
        }
        const size_t outFrames = resampler_.ProcessStereo(
            stereoScratch_.data(), frames, resampledScratch_.data(), resampledScratch_.size() / 2);
        mixer_->PushInputFrames(params_.channelSlot, resampledScratch_.data(), outFrames);
    } else {
        const size_t neededIn = std::clamp<size_t>(
            static_cast<size_t>(std::ceil(frames * resampler_.CurrentRatio())),
            1,
            stereoScratch_.size() / 2);
        const size_t popped = mixer_->PopOutputFrames(params_.channelSlot, stereoScratch_.data(), neededIn);

        const float* outPtr = stereoScratch_.data();
        if (!resampler_.IsBypass()) {
            const size_t resampled = resampler_.ProcessStereo(
                stereoScratch_.data(), popped, resampledScratch_.data(), frames);
            if (resampled < frames) {
                std::memset(resampledScratch_.data() + resampled * 2, 0, (frames - resampled) * 2 * sizeof(float));
            }
            outPtr = resampledScratch_.data();
        }

        void* bufL = channelBuffers_[0].buffers[bufIdx];
        void* bufR = (channels_ > 1) ? channelBuffers_[1].buffers[bufIdx] : nullptr;
        for (size_t f = 0; f < frames; ++f) {
            WriteAsioSample(bufL, f, outPtr[f * 2], sampleType_);
            if (bufR) {
                WriteAsioSample(bufR, f, outPtr[f * 2 + 1], sampleType_);
            }
        }
        if (asioDriver_) {
            static_cast<IASIO*>(asioDriver_)->outputReady();
        }
    }
}

void AsioEndpointStream::OnSampleRateChanged(double sRate) noexcept {
    if (static_cast<uint32_t>(std::lrint(sRate)) != sampleRate_) {
        needsReconnect_.store(true, std::memory_order_release);
    }
}

void AsioEndpointStream::OnResetRequest() noexcept {
    needsReconnect_.store(true, std::memory_order_release);
}

} // namespace scammixer
