#include "scammixer/WasapiBackend.h"
#include "scammixer/DspUtils.h"
#include "scammixer/MixerCore.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace scammixer {

namespace {

bool IsFloatFormat(const WAVEFORMATEX* wfx) noexcept {
    if (!wfx) return false;
    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

void DecodePcmToFloat(
    const uint8_t* src,
    float* dst,
    size_t samples,
    uint32_t bitsPerSample,
    bool isFloat) noexcept {
    if (isFloat && bitsPerSample == 32) {
        std::memcpy(dst, src, samples * sizeof(float));
        return;
    }
    if (!isFloat && bitsPerSample == 16) {
        if ((reinterpret_cast<uintptr_t>(src) & 1u) == 0u) {
            dsp::DecodeInt16ToFloat(reinterpret_cast<const int16_t*>(src), dst, samples, 1.0f);
            return;
        }
        const auto* p = reinterpret_cast<const int16_t*>(src);
        constexpr float scale = 1.0f / 32768.0f;
        for (size_t i = 0; i < samples; ++i) {
            dst[i] = static_cast<float>(p[i]) * scale;
        }
        return;
    }
    if (!isFloat && bitsPerSample == 24) {
        constexpr float scale = 1.0f / 8388608.0f;
        for (size_t i = 0; i < samples; ++i) {
            const int32_t v = (static_cast<int32_t>(src[i * 3]) << 8) |
                              (static_cast<int32_t>(src[i * 3 + 1]) << 16) |
                              (static_cast<int32_t>(static_cast<int8_t>(src[i * 3 + 2])) << 24);
            dst[i] = static_cast<float>(v >> 8) * scale;
        }
        return;
    }
    if (!isFloat && bitsPerSample == 32) {
        const auto* p = reinterpret_cast<const int32_t*>(src);
        constexpr float scale = 1.0f / 2147483648.0f;
        for (size_t i = 0; i < samples; ++i) {
            dst[i] = static_cast<float>(p[i]) * scale;
        }
        return;
    }
    std::memset(dst, 0, samples * sizeof(float));
}

void EncodeFloatToPcm(
    const float* src,
    uint8_t* dst,
    size_t samples,
    uint32_t bitsPerSample,
    bool isFloat) noexcept {
    if (isFloat && bitsPerSample == 32) {
        std::memcpy(dst, src, samples * sizeof(float));
        return;
    }
    if (!isFloat && bitsPerSample == 16) {
        if ((reinterpret_cast<uintptr_t>(dst) & 1u) == 0u) {
            dsp::EncodeFloatToInt16(src, reinterpret_cast<int16_t*>(dst), samples, 1.0f);
            return;
        }
        auto* p = reinterpret_cast<int16_t*>(dst);
        for (size_t i = 0; i < samples; ++i) {
            const float s = std::clamp(src[i], -1.0f, 1.0f);
            p[i] = static_cast<int16_t>(std::lrintf(s * 32767.0f));
        }
        return;
    }
    if (!isFloat && bitsPerSample == 24) {
        for (size_t i = 0; i < samples; ++i) {
            const float s = std::clamp(src[i], -1.0f, 1.0f);
            const int32_t v = static_cast<int32_t>(std::lrintf(s * 8388607.0f));
            dst[i * 3] = static_cast<uint8_t>(v & 0xFF);
            dst[i * 3 + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
            dst[i * 3 + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        }
        return;
    }
    if (!isFloat && bitsPerSample == 32) {
        auto* p = reinterpret_cast<int32_t*>(dst);
        for (size_t i = 0; i < samples; ++i) {
            const float s = std::clamp(src[i], -1.0f, 1.0f);
            p[i] = static_cast<int32_t>(static_cast<double>(s) * 2147483647.0);
        }
        return;
    }
    std::memset(dst, 0, samples * (bitsPerSample / 8));
}

} // namespace

WasapiEndpointStream::~WasapiEndpointStream() {
    Close();
}

bool WasapiEndpointStream::Open(const EndpointOpenParams& params, MixerCore* mixer) {
    Close();
    params_ = params;
    mixer_ = mixer;
    needsReconnect_.store(false, std::memory_order_relaxed);

    if (params_.deviceId.empty() || !mixer_) {
        state_.store(DeviceConnectionState::Unassigned, std::memory_order_relaxed);
        return false;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDevice(params_.deviceId.c_str(), &device);
    enumerator->Release();
    if (FAILED(hr) || !device) {
        state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
        return false;
    }
    device_ = device;

    IAudioClient* audioClient = nullptr;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&audioClient));
    if (FAILED(hr) || !audioClient) {
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }
    audioClient_ = audioClient;

    WAVEFORMATEX* mixFormat = nullptr;
    hr = audioClient->GetMixFormat(&mixFormat);
    if (FAILED(hr) || !mixFormat) {
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    bool initialized = false;
    WAVEFORMATEX* activeFormat = mixFormat;

    if (params_.mode == AudioBackendMode::WasapiExclusive && !params_.isLoopbackCapture) {
        // Exclusive mode uses requested sample rate if supported, otherwise mix format rate
        WAVEFORMATEXTENSIBLE exclFmt{};
        exclFmt.Format = *mixFormat;
        exclFmt.Format.nSamplesPerSec = params_.targetSampleRate;
        exclFmt.Format.nAvgBytesPerSec = exclFmt.Format.nSamplesPerSec * exclFmt.Format.nBlockAlign;

        WAVEFORMATEX* closest = nullptr;
        hr = audioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &exclFmt.Format, &closest);
        if (hr == S_OK) {
            std::memcpy(mixFormat, &exclFmt.Format, sizeof(WAVEFORMATEX));
        } else if (closest) {
            CoTaskMemFree(mixFormat);
            mixFormat = closest;
            activeFormat = mixFormat;
        }

        REFERENCE_TIME hnsPeriod = static_cast<REFERENCE_TIME>(
            (10000000.0 * params_.targetBufferFrames) / activeFormat->nSamplesPerSec + 0.5);
        REFERENCE_TIME minPeriod = 0;
        audioClient->GetDevicePeriod(nullptr, &minPeriod);
        hnsPeriod = std::max(hnsPeriod, minPeriod);

        hr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_EXCLUSIVE,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            hnsPeriod,
            hnsPeriod,
            activeFormat,
            nullptr);

        if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
            UINT32 alignedFrames = 0;
            audioClient->GetBufferSize(&alignedFrames);
            audioClient->Release();
            audioClient_ = nullptr;
            audioClient = nullptr;

            hnsPeriod = static_cast<REFERENCE_TIME>(
                (10000000.0 * alignedFrames) / activeFormat->nSamplesPerSec + 0.5);
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&audioClient));
            if (SUCCEEDED(hr) && audioClient) {
                audioClient_ = audioClient;
                hr = audioClient->Initialize(
                    AUDCLNT_SHAREMODE_EXCLUSIVE,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    hnsPeriod,
                    hnsPeriod,
                    activeFormat,
                    nullptr);
            }
        }
        initialized = SUCCEEDED(hr);
    }

    if (!initialized &&
        params_.mode == AudioBackendMode::WasapiShared &&
        !params_.isLoopbackCapture &&
        params_.targetBufferFrames <= 128) {
        // UltraLow preset attempts IAudioClient3 low-period shared streaming;
        // standard Low/Balanced/Stable presets use double-buffered 20ms Shared mode for glitch-free audiodg timing.
        IAudioClient3* client3 = nullptr;
        if (SUCCEEDED(audioClient->QueryInterface(__uuidof(IAudioClient3), reinterpret_cast<void**>(&client3))) && client3) {
            UINT32 defaultPeriod = 0, fundamentalPeriod = 0, minPeriod = 0, maxPeriod = 0;
            if (SUCCEEDED(client3->GetSharedModeEnginePeriod(
                    activeFormat, &defaultPeriod, &fundamentalPeriod, &minPeriod, &maxPeriod))) {
                UINT32 chosenPeriod = std::clamp(params_.targetBufferFrames, minPeriod, maxPeriod);
                if (fundamentalPeriod > 0) {
                    const UINT32 steps = std::max<UINT32>(1, (chosenPeriod + fundamentalPeriod / 2) / fundamentalPeriod);
                    chosenPeriod = std::clamp(steps * fundamentalPeriod, minPeriod, maxPeriod);
                }
                hr = client3->InitializeSharedAudioStream(
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    chosenPeriod,
                    activeFormat,
                    nullptr);
                if (SUCCEEDED(hr)) {
                    initialized = true;
                }
            }
            client3->Release();
        }
    }

    if (!initialized) {
        // Standard event-driven Shared Mode or Loopback Capture fallback
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (params_.isLoopbackCapture) {
            flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        }
        const REFERENCE_TIME hnsBuffer = params_.isLoopbackCapture ? 0 : 200000; // 20ms max shared ring
        hr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            flags,
            hnsBuffer,
            0,
            activeFormat,
            nullptr);

        if (FAILED(hr) && params_.isLoopbackCapture) {
            // Some virtual drivers disallow EVENTCALLBACK on Loopback; fall back to polling loopback
            hr = audioClient->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_LOOPBACK,
                200000,
                0,
                activeFormat,
                nullptr);
        }
        initialized = SUCCEEDED(hr);
    }

    if (!initialized) {
        CoTaskMemFree(mixFormat);
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    deviceSampleRate_ = activeFormat->nSamplesPerSec;
    deviceChannels_ = activeFormat->nChannels;
    bitsPerSample_ = activeFormat->wBitsPerSample;
    isFloat_ = IsFloatFormat(activeFormat);
    CoTaskMemFree(mixFormat);

    UINT32 actualFrames = 0;
    audioClient->GetBufferSize(&actualFrames);
    bufferFrames_ = actualFrames;

    REFERENCE_TIME defPeriod = 0, minPeriod = 0, streamLat = 0;
    audioClient->GetDevicePeriod(&defPeriod, &minPeriod);
    audioClient->GetStreamLatency(&streamLat);
    const double periodMs = (params_.mode == AudioBackendMode::WasapiExclusive)
        ? (static_cast<double>(bufferFrames_) * 1000.0 / deviceSampleRate_)
        : (static_cast<double>(defPeriod) / 10000.0);
    latencyMs_ = periodMs + (static_cast<double>(streamLat) / 10000.0);

    HANDLE hSampleEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE hStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hSampleEvent || !hStopEvent) {
        if (hSampleEvent) CloseHandle(hSampleEvent);
        if (hStopEvent) CloseHandle(hStopEvent);
        Close();
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }
    sampleEvent_ = hSampleEvent;
    stopEvent_ = hStopEvent;

    // SetEventHandle succeeds only if AUDCLNT_STREAMFLAGS_EVENTCALLBACK was accepted
    audioClient->SetEventHandle(hSampleEvent);

    if (params_.direction == EndpointDirection::Capture || params_.isLoopbackCapture) {
        IAudioCaptureClient* cap = nullptr;
        hr = audioClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cap));
        if (FAILED(hr) || !cap) {
            Close();
            state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
            return false;
        }
        captureClient_ = cap;
    } else {
        IAudioRenderClient* ren = nullptr;
        hr = audioClient->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&ren));
        if (FAILED(hr) || !ren) {
            Close();
            state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
            return false;
        }
        renderClient_ = ren;
    }

    // Pre-allocate all scratch buffers & resampler before real-time loop starts
    const size_t maxScratchFrames = std::max<size_t>(bufferFrames_ * 4, kMaxBlockFrames);
    convertScratch_.assign(maxScratchFrames * std::max<uint32_t>(2, deviceChannels_), 0.0f);
    stereoScratch_.assign(maxScratchFrames * 2, 0.0f);
    resampledScratch_.assign(maxScratchFrames * 4, 0.0f);

    if (params_.direction == EndpointDirection::Capture || params_.isLoopbackCapture) {
        resampler_.Configure(deviceSampleRate_, mixer_->SampleRate(), maxScratchFrames);
    } else {
        resampler_.Configure(mixer_->SampleRate(), deviceSampleRate_, maxScratchFrames);
    }

    state_.store(DeviceConnectionState::Connected, std::memory_order_relaxed);
    return true;
}

bool WasapiEndpointStream::Start() {
    if (running_.load(std::memory_order_relaxed)) {
        return true;
    }
    auto* audioClient = static_cast<IAudioClient*>(audioClient_);
    if (!audioClient) {
        return false;
    }

    if (renderClient_) {
        // Pre-fill initial silent buffer so WASAPI start never glitches
        auto* ren = static_cast<IAudioRenderClient*>(renderClient_);
        BYTE* data = nullptr;
        if (SUCCEEDED(ren->GetBuffer(bufferFrames_, &data)) && data) {
            std::memset(data, 0, bufferFrames_ * deviceChannels_ * (bitsPerSample_ / 8));
            ren->ReleaseBuffer(bufferFrames_, AUDCLNT_BUFFERFLAGS_SILENT);
        }
    }

    const HRESULT hr = audioClient->Start();
    if (FAILED(hr)) {
        state_.store(DeviceConnectionState::Error, std::memory_order_relaxed);
        return false;
    }

    ResetEvent(static_cast<HANDLE>(stopEvent_));
    running_.store(true, std::memory_order_release);
    worker_ = std::thread(&WasapiEndpointStream::WorkerLoop, this);
    return true;
}

void WasapiEndpointStream::Stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (stopEvent_) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (audioClient_) {
        static_cast<IAudioClient*>(audioClient_)->Stop();
    }
}

void WasapiEndpointStream::Close() {
    Stop();
    if (captureClient_) {
        static_cast<IAudioCaptureClient*>(captureClient_)->Release();
        captureClient_ = nullptr;
    }
    if (renderClient_) {
        static_cast<IAudioRenderClient*>(renderClient_)->Release();
        renderClient_ = nullptr;
    }
    if (loopbackSilenceClient_) {
        static_cast<IAudioClient*>(loopbackSilenceClient_)->Release();
        loopbackSilenceClient_ = nullptr;
    }
    if (audioClient_) {
        static_cast<IAudioClient*>(audioClient_)->Release();
        audioClient_ = nullptr;
    }
    if (device_) {
        static_cast<IMMDevice*>(device_)->Release();
        device_ = nullptr;
    }
    if (sampleEvent_) {
        CloseHandle(static_cast<HANDLE>(sampleEvent_));
        sampleEvent_ = nullptr;
    }
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
    state_.store(DeviceConnectionState::Unassigned, std::memory_order_relaxed);
}

EndpointRuntimeInfo WasapiEndpointStream::GetRuntimeInfo() const noexcept {
    EndpointRuntimeInfo info{};
    info.state = state_.load(std::memory_order_relaxed);
    info.actualSampleRate = deviceSampleRate_;
    info.actualChannels = deviceChannels_;
    info.bufferFrames = bufferFrames_;
    info.latencyMs = latencyMs_;
    return info;
}

bool WasapiEndpointStream::NeedsReconnect() const noexcept {
    return needsReconnect_.load(std::memory_order_acquire);
}

void WasapiEndpointStream::WorkerLoop() {
    dsp::EnableAudioThreadDenormalFlush();
    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD taskIndex = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    if (hMmcss) {
        AvSetMmThreadPriority(hMmcss, AVRT_PRIORITY_CRITICAL);
    }

    auto* audioClient = static_cast<IAudioClient*>(audioClient_);
    auto* capClient = static_cast<IAudioCaptureClient*>(captureClient_);
    auto* renClient = static_cast<IAudioRenderClient*>(renderClient_);

    HANDLE waitHandles[2] = {
        static_cast<HANDLE>(stopEvent_),
        static_cast<HANDLE>(sampleEvent_)
    };

    const bool isCapture = (capClient != nullptr);

    while (running_.load(std::memory_order_acquire)) {
        const DWORD waitTimeout = params_.isLoopbackCapture ? 5 : 200;
        const DWORD waitRes = WaitForMultipleObjects(2, waitHandles, FALSE, waitTimeout);
        if (waitRes == WAIT_OBJECT_0) {
            break; // Stop event signaled
        }

        if (isCapture) {
            UINT32 packetFrames = 0;
            HRESULT hr = capClient->GetNextPacketSize(&packetFrames);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
                needsReconnect_.store(true, std::memory_order_release);
                break;
            }

            if (packetFrames == 0 && params_.isLoopbackCapture && waitRes == WAIT_TIMEOUT) {
                // Loopback emits no packets while no app plays sound; push silence to keep mixer synced
                const size_t silFrames = std::min<size_t>(mixer_->BlockFrames(), stereoScratch_.size() / 2);
                std::memset(stereoScratch_.data(), 0, silFrames * 2 * sizeof(float));
                mixer_->PushInputFrames(params_.channelSlot, stereoScratch_.data(), silFrames);
                continue;
            }

            while (SUCCEEDED(hr) && packetFrames > 0) {
                BYTE* pData = nullptr;
                UINT32 framesAvailable = 0;
                DWORD flags = 0;
                hr = capClient->GetBuffer(&pData, &framesAvailable, &flags, nullptr, nullptr);
                if (FAILED(hr)) {
                    break;
                }

                const size_t safeFrames = std::min<size_t>(framesAvailable, stereoScratch_.size() / 2);
                const bool isSilentPacket = ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || pData == nullptr);
                if (!isSilentPacket) {
                    DecodePcmToFloat(
                        pData,
                        convertScratch_.data(),
                        safeFrames * deviceChannels_,
                        bitsPerSample_,
                        isFloat_);
                    dsp::ConvertToStereoFloat(
                        convertScratch_.data(),
                        deviceChannels_,
                        stereoScratch_.data(),
                        safeFrames);
                }

                capClient->ReleaseBuffer(framesAvailable);

                // Clock-drift PI controller keeps input ring near target fill
                const double targetFill = static_cast<double>(mixer_->TargetRingBufferFillFrames());
                const double currFill = static_cast<double>(mixer_->InputAvailableFrames(params_.channelSlot));
                resampler_.UpdateDriftControl((currFill - targetFill) / std::max(targetFill, 1.0));

                const size_t maxOut = resampledScratch_.size() / 2;
                if (isSilentPacket &&
                    safeFrames <= maxOut &&
                    resampler_.IsBypass() &&
                    resampler_.IsHistorySilent()) {
                    resampler_.AdvanceSilent(safeFrames);
                    std::memset(resampledScratch_.data(), 0, safeFrames * 2 * sizeof(float));
                    mixer_->PushInputFrames(params_.channelSlot, resampledScratch_.data(), safeFrames);
                } else {
                    if (isSilentPacket) {
                        std::memset(stereoScratch_.data(), 0, safeFrames * 2 * sizeof(float));
                    }
                    const size_t outFrames = resampler_.ProcessStereo(
                        stereoScratch_.data(), safeFrames, resampledScratch_.data(), maxOut);
                    mixer_->PushInputFrames(params_.channelSlot, resampledScratch_.data(), outFrames);
                }

                hr = capClient->GetNextPacketSize(&packetFrames);
            }

            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
                needsReconnect_.store(true, std::memory_order_release);
                break;
            }
        } else if (renClient) {
            UINT32 padding = 0;
            HRESULT hr = S_OK;
            if (params_.mode == AudioBackendMode::WasapiShared) {
                hr = audioClient->GetCurrentPadding(&padding);
            }
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
                needsReconnect_.store(true, std::memory_order_release);
                break;
            }

            const UINT32 framesToWrite = (bufferFrames_ > padding) ? (bufferFrames_ - padding) : 0;
            if (framesToWrite == 0) {
                continue;
            }

            BYTE* pData = nullptr;
            hr = renClient->GetBuffer(framesToWrite, &pData);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                state_.store(DeviceConnectionState::Disconnected, std::memory_order_relaxed);
                needsReconnect_.store(true, std::memory_order_release);
                break;
            }
            if (SUCCEEDED(hr) && pData) {
                const double targetFill = static_cast<double>(mixer_->TargetRingBufferFillFrames());
                const double currFill = static_cast<double>(mixer_->OutputAvailableFrames(params_.channelSlot));
                // If output ring is fuller than target, increase step slightly to consume faster
                resampler_.UpdateDriftControl((currFill - targetFill) / std::max(targetFill, 1.0));

                const size_t neededIn = std::clamp<size_t>(
                    resampler_.RequiredInputFrames(framesToWrite),
                    1,
                    stereoScratch_.size() / 2);

                // PopOutputFrames zero-fills any underrun tail up to neededIn, keeping timeline continuous.
                mixer_->PopOutputFrames(params_.channelSlot, stereoScratch_.data(), neededIn);

                if (neededIn == framesToWrite &&
                    resampler_.IsBypass() &&
                    resampler_.IsHistorySilent() &&
                    dsp::IsBufferSilent(stereoScratch_.data(), neededIn * 2)) {
                    resampler_.AdvanceSilent(neededIn);
                    renClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
                } else {
                    const size_t produced = resampler_.ProcessStereo(
                        stereoScratch_.data(), neededIn, resampledScratch_.data(), framesToWrite);
                    dsp::ConvertFromStereoFloat(
                        resampledScratch_.data(), convertScratch_.data(), deviceChannels_, produced);
                    if (produced < framesToWrite) {
                        std::memset(
                            convertScratch_.data() + produced * deviceChannels_,
                            0,
                            (framesToWrite - produced) * deviceChannels_ * sizeof(float));
                    }

                    EncodeFloatToPcm(
                        convertScratch_.data(),
                        pData,
                        static_cast<size_t>(framesToWrite) * deviceChannels_,
                        bitsPerSample_,
                        isFloat_);
                    renClient->ReleaseBuffer(framesToWrite, 0);
                }
            }
        }
    }

    if (hMmcss) {
        AvRevertMmThreadCharacteristics(hMmcss);
    }
    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
}

} // namespace scammixer
