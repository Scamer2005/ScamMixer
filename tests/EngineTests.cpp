#include "scammixer/AdaptiveResampler.h"
#include "scammixer/DspUtils.h"
#include "scammixer/LockFreeRingBuffer.h"
#include "scammixer/MixerCore.h"
#include "scammixer/Uac1Device.h"
#include "scammixer/UsbipProtocol.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

using namespace scammixer;

#define SM_CHECK(cond)                                                              \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__          \
                      << " -> " << #cond << "\n";                                   \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

namespace {

constexpr float kPi = 3.14159265358979323846f;

void TestDbConversions() {
    SM_CHECK(std::abs(dsp::DbToLinear(0.0f) - 1.0f) < 1e-5f);
    SM_CHECK(std::abs(dsp::DbToLinear(6.0f) - 1.9952623f) < 1e-4f);
    SM_CHECK(dsp::DbToLinear(-60.0f) == 0.0f);
    SM_CHECK(std::abs(dsp::LinearToDb(1.0f)) < 1e-4f);
    std::cout << "[PASS] TestDbConversions\n";
}

void TestRingBufferSpscConcurrency() {
    LockFreeRingBuffer rb(1024, 2);
    constexpr size_t totalFrames = 200000;
    std::atomic<bool> producerDone{false};

    std::thread producer([&]() {
        std::vector<float> chunk(128 * 2);
        size_t sent = 0;
        while (sent < totalFrames) {
            const size_t n = std::min<size_t>(128, totalFrames - sent);
            for (size_t i = 0; i < n; ++i) {
                const float val = static_cast<float>(sent + i);
                chunk[i * 2] = val;
                chunk[i * 2 + 1] = -val;
            }
            size_t pushed = 0;
            while (pushed < n) {
                pushed += rb.Push(chunk.data() + pushed * 2, n - pushed);
            }
            sent += n;
        }
        producerDone.store(true, std::memory_order_release);
    });

    std::vector<float> out(96 * 2);
    size_t received = 0;
    while (received < totalFrames) {
        const size_t popped = rb.Pop(out.data(), 96);
        for (size_t i = 0; i < popped; ++i) {
            const float expected = static_cast<float>(received + i);
            SM_CHECK(out[i * 2] == expected);
            SM_CHECK(out[i * 2 + 1] == -expected);
        }
        received += popped;
    }

    producer.join();
    SM_CHECK(producerDone.load());
    SM_CHECK(rb.AvailableReadFrames() == 0);
    std::cout << "[PASS] TestRingBufferSpscConcurrency (200k frames lock-free)\n";
}

void TestAdaptiveResampler441To48() {
    AdaptiveResampler resampler;
    resampler.Configure(44100, 48000, 1024);

    constexpr size_t inFrames = 441;
    std::vector<float> in(inFrames * 2);
    for (size_t i = 0; i < inFrames; ++i) {
        const float s = std::sin(2.0f * kPi * 440.0f * static_cast<float>(i) / 44100.0f);
        in[i * 2] = s;
        in[i * 2 + 1] = s;
    }

    std::vector<float> out(1024 * 2);
    const size_t produced = resampler.ProcessStereo(in.data(), inFrames, out.data(), 1024);
    // 441 frames @ 44.1kHz -> ~480 frames @ 48kHz
    SM_CHECK(produced >= 478 && produced <= 482);
    const auto stats = dsp::ComputeStereoMeter(out.data(), produced);
    SM_CHECK(stats.peakLeft > 0.90f && stats.peakLeft <= 1.05f);
    std::cout << "[PASS] TestAdaptiveResampler441To48 (produced=" << produced << " frames)\n";
}

void TestFourInputsTwoIndependentOutputsAndSoloMute() {
    MixerCore mixer;
    mixer.Configure(48000, 256);

    // Enable all 4 inputs (3 HW + 1 Virtual) and both outputs
    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        mixer.SetInputEnabled(i, true);
        mixer.SetInputGainDb(i, -6.0f);
        mixer.SetInputMute(i, false);
        mixer.SetInputSolo(i, false);
    }
    mixer.SetOutputEnabled(0, true);
    mixer.SetOutputEnabled(1, true);

    std::vector<float> buf(256 * 2);
    for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
        const float amp = 0.2f;
        for (size_t f = 0; f < 256; ++f) {
            const float freq = 220.0f * static_cast<float>(ch + 1);
            const float val = amp * std::sin(2.0f * kPi * freq * static_cast<float>(f) / 48000.0f);
            buf[f * 2] = val;
            buf[f * 2 + 1] = val;
        }
        SM_CHECK(mixer.PushInputFrames(ch, buf.data(), 256) == 256);
    }

    mixer.ProcessBlock(256);

    std::vector<float> hwOut(256 * 2);
    std::vector<float> virtOut(256 * 2);
    SM_CHECK(mixer.PopOutputFrames(0, hwOut.data(), 256) == 256);
    SM_CHECK(mixer.PopOutputFrames(1, virtOut.data(), 256) == 256);

    for (size_t i = 0; i < 256 * 2; ++i) {
        SM_CHECK(std::abs(hwOut[i] - virtOut[i]) < 1e-6f);
    }
    SM_CHECK(mixer.Telemetry().outputMeters[0].peakLeft > 0.1f);
    SM_CHECK(mixer.Telemetry().outputMeters[1].peakLeft > 0.1f);

    // Test independent disabling: turn off HW Output (0), keep ScamMixer Out (1) active
    mixer.SetOutputEnabled(0, false);
    for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
        std::fill(buf.begin(), buf.end(), 0.25f);
        mixer.PushInputFrames(ch, buf.data(), 256);
    }
    mixer.ProcessBlock(256);
    SM_CHECK(mixer.OutputAvailableFrames(0) == 0);
    SM_CHECK(mixer.OutputAvailableFrames(1) == 256);
    SM_CHECK(mixer.PopOutputFrames(1, virtOut.data(), 256) == 256);
    SM_CHECK(mixer.Telemetry().outputMeters[1].peakLeft > 0.1f);

    // Test Solo: solo channel 3 (ScamMixer Input), push silence on ch3 and signal on ch0..2
    mixer.SetOutputEnabled(0, true);
    mixer.SetInputSolo(3, true);
    for (int iter = 0; iter < 5; ++iter) {
        for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
            std::fill(buf.begin(), buf.end(), (ch == 3) ? 0.0f : 0.4f);
            mixer.PushInputFrames(ch, buf.data(), 256);
        }
        mixer.ProcessBlock(256);
        mixer.PopOutputFrames(0, hwOut.data(), 256);
        mixer.PopOutputFrames(1, virtOut.data(), 256);
    }
    SM_CHECK(mixer.Telemetry().outputMeters[0].peakLeft < 0.02f);

    std::cout << "[PASS] TestFourInputsTwoIndependentOutputsAndSoloMute\n";
}

void TestLongRunStressStability() {
    MixerCore mixer;
    mixer.Configure(48000, 128);
    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        mixer.SetInputEnabled(i, true);
        mixer.SetInputGainDb(i, -12.0f);
    }
    mixer.SetOutputEnabled(0, true);
    mixer.SetOutputEnabled(1, true);

    std::vector<float> in(128 * 2, 0.1f);
    std::vector<float> out0(128 * 2);
    std::vector<float> out1(128 * 2);

    // Simulate 100,000 blocks (~4.4 minutes @ 128/48kHz) in tight real-time loop
    for (int b = 0; b < 100000; ++b) {
        for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
            mixer.PushInputFrames(ch, in.data(), 128);
        }
        mixer.ProcessBlock(128);
        mixer.PopOutputFrames(0, out0.data(), 128);
        mixer.PopOutputFrames(1, out1.data(), 128);
    }
    SM_CHECK(mixer.Telemetry().xrunCount.load() == 0);
    std::cout << "[PASS] TestLongRunStressStability (100,000 blocks, 0 xruns)\n";
}

void TestPerOutputRoutingMatrix() {
    MixerCore mixer;
    mixer.Configure(48000, 256);

    // Scenario: Ch0 (Mic) muted on HW Output (A1=false), active on ScamMixer Out (B1=true).
    // Ch3 (ScamMixer Input / Music) active on BOTH outputs (A1=true, B1=true).
    mixer.SetInputEnabled(0, true);
    mixer.SetInputGainDb(0, 0.0f);
    mixer.SetInputRouting(0, 0, false); // Not on HW Out
    mixer.SetInputRouting(0, 1, true);  // On ScamMixer Out

    mixer.SetInputEnabled(3, true);
    mixer.SetInputGainDb(3, 0.0f);
    mixer.SetInputRouting(3, 0, true);
    mixer.SetInputRouting(3, 1, true);

    mixer.SetOutputEnabled(0, true);
    mixer.SetOutputEnabled(1, true);

    std::vector<float> micBuf(256 * 2, 0.4f);
    std::vector<float> musicBuf(256 * 2, 0.2f);
    std::vector<float> hwOut(256 * 2);
    std::vector<float> virtOut(256 * 2);

    // Run 6 blocks so 5ms send smoothers settle cleanly
    for (int iter = 0; iter < 6; ++iter) {
        mixer.PushInputFrames(0, micBuf.data(), 256);
        mixer.PushInputFrames(3, musicBuf.data(), 256);
        mixer.ProcessBlock(256);
        mixer.PopOutputFrames(0, hwOut.data(), 256);
        mixer.PopOutputFrames(1, virtOut.data(), 256);
    }

    // HW Out should only contain music (0.2), Virtual Out should contain mic + music (~0.6)
    SM_CHECK(std::abs(hwOut[200] - 0.2f) < 0.02f);
    SM_CHECK(std::abs(virtOut[200] - 0.6f) < 0.02f);
    std::cout << "[PASS] TestPerOutputRoutingMatrix (Mic->B1 only, VirtualIn->A1+B1)\n";
}

void TestUac1DescriptorsAndAudioLoopback() {
    MixerCore mixer;
    mixer.Configure(48000, 480);
    mixer.SetInputEnabled(kVirtualInputIndex, true);
    mixer.SetInputGainDb(kVirtualInputIndex, 0.0f);
    mixer.SetInputRouting(kVirtualInputIndex, kVirtualOutputIndex, true);
    mixer.SetOutputEnabled(kVirtualOutputIndex, true);
    mixer.SetOutputGainDb(kVirtualOutputIndex, 0.0f);

    uac1::Uac1Device dev;
    dev.BindMixer(&mixer);
    dev.ConfigureSampleRate(48000);

    // Verify Device + Config + String descriptors
    const auto& devDesc = dev.Descriptors().DeviceDescriptor();
    const auto& cfgDesc = dev.Descriptors().ConfigurationDescriptor();
    SM_CHECK(devDesc.size() == 18);
    SM_CHECK(cfgDesc.size() == 194);

    // SET_CONFIGURATION(1), SET_INTERFACE(1, 1), SET_INTERFACE(2, 1)
    const uint8_t setCfg1[8] = {0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    SM_CHECK(dev.HandleControl(uac1::SetupPacket::Parse(setCfg1), nullptr, 0).status == uac1::kUsbipStatusOk);
    SM_CHECK(dev.IsConfigured());

    const uint8_t setIf1Alt1[8] = {0x01, 0x0B, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00};
    const uint8_t setIf2Alt1[8] = {0x01, 0x0B, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00};
    SM_CHECK(dev.HandleControl(uac1::SetupPacket::Parse(setIf1Alt1), nullptr, 0).status == uac1::kUsbipStatusOk);
    SM_CHECK(dev.HandleControl(uac1::SetupPacket::Parse(setIf2Alt1), nullptr, 0).status == uac1::kUsbipStatusOk);
    SM_CHECK(dev.IsPlaybackActive());
    SM_CHECK(dev.IsCaptureActive());

    // Write 480 stereo frames of 16-bit PCM (0.5 amplitude) -> Mixer -> Capture IN
    std::vector<uint8_t> pcmIn(480 * 4);
    for (size_t f = 0; f < 480; ++f) {
        const float val = 0.5f * std::sin(2.0f * kPi * 1000.0f * static_cast<float>(f) / 48000.0f);
        const int16_t s = static_cast<int16_t>(std::lrintf(val * 32767.0f));
        pcmIn[f * 4 + 0] = static_cast<uint8_t>(static_cast<uint16_t>(s) & 0xFFu);
        pcmIn[f * 4 + 1] = static_cast<uint8_t>((static_cast<uint16_t>(s) >> 8) & 0xFFu);
        pcmIn[f * 4 + 2] = pcmIn[f * 4 + 0];
        pcmIn[f * 4 + 3] = pcmIn[f * 4 + 1];
    }

    // Feed 2 blocks so MixerCore + send smoothers reach steady state
    for (int iter = 0; iter < 3; ++iter) {
        SM_CHECK(dev.WritePlaybackPcm(pcmIn.data(), pcmIn.size()) == pcmIn.size());
        mixer.ProcessBlock(480);
    }

    std::vector<uint8_t> pcmOut(480 * 4, 0);
    dev.ReadCapturePcm(pcmOut.data(), pcmOut.size());

    int16_t maxSample = 0;
    for (size_t f = 0; f < 480; ++f) {
        const int16_t l = static_cast<int16_t>(
            static_cast<uint16_t>(pcmOut[f * 4 + 0]) | (static_cast<uint16_t>(pcmOut[f * 4 + 1]) << 8));
        maxSample = std::max<int16_t>(maxSample, static_cast<int16_t>(std::abs(l)));
    }
    SM_CHECK(maxSample > 10000);
    std::cout << "[PASS] TestUac1DescriptorsAndAudioLoopback (capture peak=" << maxSample << ")\n";
}

void TestUsbipCodecAndIsoTimeline() {
    usbip::ExportedDeviceInfo info{};
    const auto devlist = usbip::EncodeDevlistReply({info});
    SM_CHECK(devlist.size() == usbip::kOpHeaderSize + 4 + usbip::kDeviceInfoSize + 12);

    usbip::OpHeader op{};
    SM_CHECK(usbip::OpHeader::Decode(devlist.data(), devlist.size(), op));
    SM_CHECK(op.version == usbip::kProtocolVersion);
    SM_CHECK(op.code == usbip::kOpRepDevlist);

    const auto impOk = usbip::EncodeImportReply(0, &info);
    SM_CHECK(impOk.size() == usbip::kOpHeaderSize + usbip::kDeviceInfoSize);

    usbip::SubmitRequest req{};
    req.header.sequence = 42;
    req.header.direction = usbip::kDirectionIn;
    req.header.ep = 2;
    req.body.numberOfPackets = 2;
    req.isoPackets = {{0, 192, 0, 0}, {192, 192, 0, 0}};
    std::vector<uint8_t> payload(384, 0x5A);
    usbip::MarkIsoPacketsOk(req.isoPackets, payload.size());
    const auto ret = usbip::EncodeRetSubmit(req, usbip::kStatusOk, 384, payload.data(), payload.size(), req.isoPackets, 0);
    SM_CHECK(ret.size() == usbip::kRetHeaderSize + payload.size() + 2 * usbip::kIsoPacketSize);

    usbip::IsoTimeline tl;
    const auto t0 = std::chrono::steady_clock::now();
    const auto d1 = tl.Reserve(1, 10, t0);
    const auto d2 = tl.Reserve(1, 10, t0);
    SM_CHECK(d1 - t0 == std::chrono::milliseconds(10));
    SM_CHECK(d2 - t0 == std::chrono::milliseconds(20));
    std::cout << "[PASS] TestUsbipCodecAndIsoTimeline\n";
}

void TestResamplerContinuousExactFrames() {
    auto verifyCase = [](uint32_t srcRate, uint32_t dstRate, size_t outBlockFrames, bool testDrift) {
        AdaptiveResampler r;
        r.Configure(srcRate, dstRate, 8192);

        const double freq = 440.0;
        uint64_t inSampleIndex = 0;
        std::vector<float> inBuf;
        std::vector<float> outBuf(outBlockFrames * 2, 0.0f);

        float prevOutL = 0.0f;
        bool hasPrev = false;
        double maxJump = 0.0;

        for (int b = 0; b < 1500; ++b) {
            if (testDrift) {
                const double err = (b < 500) ? 0.30 : ((b < 1000) ? -0.30 : 0.02);
                r.UpdateDriftControl(err);
            } else if (srcRate == dstRate) {
                // Realistic 10ms burst sawtooth (+-30% every block) stays smoothed inside deadband
                r.UpdateDriftControl((b % 2 == 0) ? 0.30 : -0.30);
                SM_CHECK(r.IsBypass());
            }

            const size_t needIn = r.RequiredInputFrames(outBlockFrames);
            SM_CHECK(needIn >= 1);
            inBuf.resize(needIn * 2);
            for (size_t i = 0; i < needIn; ++i) {
                const float s = 0.5f * std::sin(
                    2.0f * kPi * static_cast<float>(freq) *
                    static_cast<float>(inSampleIndex++) / static_cast<float>(srcRate));
                inBuf[i * 2] = s;
                inBuf[i * 2 + 1] = s;
            }

            const size_t produced = r.ProcessStereo(inBuf.data(), needIn, outBuf.data(), outBlockFrames);
            SM_CHECK(produced == outBlockFrames);

            // Skip initial 4-frame history warm-up
            for (size_t i = (b == 0 ? 4 : 0); i < produced; ++i) {
                const float curL = outBuf[i * 2];
                if (hasPrev) {
                    const double diff = std::abs(static_cast<double>(curL - prevOutL));
                    if (diff > maxJump) {
                        maxJump = diff;
                    }
                }
                prevOutL = curL;
                hasPrev = true;
            }
        }

        const double expectedMaxStep = 0.5 * 2.0 * kPi * freq / static_cast<double>(dstRate);
        SM_CHECK(maxJump < expectedMaxStep * 1.8);
    };

    verifyCase(44100, 48000, 480, false);
    verifyCase(48000, 44100, 441, false);
    verifyCase(96000, 48000, 480, false);
    verifyCase(48000, 48000, 480, false);
    verifyCase(48000, 48000, 480, true);

    MixerCore mixer;
    mixer.Configure(48000, 192);
    mixer.SetInputEnabled(0, true);
    mixer.SetInputGainDb(0, 0.0f);
    mixer.SetOutputEnabled(0, true);
    mixer.SetInputStartupPrimeFrames(576);
    mixer.PrefillOutputSilence();
    SM_CHECK(mixer.OutputAvailableFrames(0) == mixer.TargetRingBufferFillFrames());
    SM_CHECK(mixer.OutputAvailableFrames(1) == mixer.TargetRingBufferFillFrames());

    // Simulate 10ms WASAPI/USB bursts (480 frames) consumed at 4ms (192 frames) with jitter:
    // priming holds until 576 frames so input ring never underruns mid-stream.
    std::vector<float> burst(480 * 2, 0.25f);
    mixer.PushInputFrames(0, burst.data(), 480);
    mixer.ProcessBlock(192);
    SM_CHECK(mixer.InputAvailableFrames(0) == 480); // Waiting for 576 prime cushion
    mixer.PushInputFrames(0, burst.data(), 480);
    mixer.ProcessBlock(192);
    SM_CHECK(mixer.InputAvailableFrames(0) == 768); // Primed and popped smoothly

    std::cout << "[PASS] TestResamplerContinuousExactFrames (0 missing frames, click-free bypass transitions)\n";
}

void TestFastPathAndZeroAllocParity() {
    // 1) EncodeRetSubmitInto matches EncodeRetSubmit byte-for-byte across multiple calls
    usbip::SubmitRequest req{};
    req.header.sequence = 77;
    req.header.direction = usbip::kDirectionIn;
    req.header.ep = 2;
    req.body.numberOfPackets = 2;
    req.isoPackets = {{0, 192, 192, 0}, {192, 192, 192, 0}};
    std::vector<uint8_t> payload(384, 0x3C);

    const auto expected = usbip::EncodeRetSubmit(req, usbip::kStatusOk, 384, payload.data(), payload.size(), req.isoPackets, 0);
    std::vector<uint8_t> reused(1024, 0xAA);
    usbip::EncodeRetSubmitInto(reused, req, usbip::kStatusOk, 384, payload.data(), payload.size(), req.isoPackets, 0);
    SM_CHECK(reused == expected);

    // 2) MixerCore silent/idle -> active 0dB -> muted -> restored continuity
    MixerCore mixer;
    mixer.Configure(48000, 192);
    mixer.SetInputEnabled(0, true);
    mixer.SetInputGainDb(0, 0.0f);
    mixer.SetOutputEnabled(0, true);
    mixer.SetOutputGainDb(0, 0.0f);

    // Idle silent block produces zero meters & zero signal
    mixer.ProcessBlock(192);
    SM_CHECK(mixer.Telemetry().inputMeters[0].peakLeft == 0.0f);
    SM_CHECK(mixer.Telemetry().outputMeters[0].peakLeft == 0.0f);
    std::vector<float> out(192 * 2, 0.0f);
    SM_CHECK(mixer.PopOutputFrames(0, out.data(), 192) == 192);
    SM_CHECK(out[100] == 0.0f);

    std::vector<float> active(192 * 2, 0.5f);
    mixer.PushInputFrames(0, active.data(), 192);
    mixer.ProcessBlock(192);
    SM_CHECK(mixer.PopOutputFrames(0, out.data(), 192) == 192);
    SM_CHECK(std::abs(out[100] - 0.5f) < 1e-5f);
    SM_CHECK(std::abs(mixer.Telemetry().outputMeters[0].peakLeft - 0.5f) < 1e-5f);

    // Mute and let 5ms smoother settle cleanly past 1e-7 threshold to exact zero
    mixer.SetInputMute(0, true);
    for (int i = 0; i < 24; ++i) {
        mixer.PushInputFrames(0, active.data(), 192);
        mixer.ProcessBlock(192);
        mixer.PopOutputFrames(0, out.data(), 192);
    }
    SM_CHECK(mixer.Telemetry().inputMeters[0].peakLeft == 0.0f);
    SM_CHECK(mixer.Telemetry().outputMeters[0].peakLeft == 0.0f);

    std::cout << "[PASS] TestFastPathAndZeroAllocParity\n";
}

void TestSimdDspAndResamplerBypassParity() {
    // Verify SSE2 + scalar tail parity across odd/unaligned sample counts
    const size_t testSizes[] = {1, 2, 3, 7, 8, 9, 15, 19, 127, 480};
    for (size_t n : testSizes) {
        std::vector<float> orig(n);
        std::vector<int16_t> pcm(n);
        std::vector<float> decoded(n);
        for (size_t i = 0; i < n; ++i) {
            orig[i] = std::sin(0.17f * static_cast<float>(i + 1)) * 0.9f;
        }

        // Encode/Decode round-trip with scaling gain = 0.5f and inverse gain = 2.0f
        dsp::EncodeFloatToInt16(orig.data(), pcm.data(), n, 0.5f);
        dsp::DecodeInt16ToFloat(pcm.data(), decoded.data(), n, 2.0f);
        for (size_t i = 0; i < n; ++i) {
            SM_CHECK(std::abs(decoded[i] - orig[i]) < 2.0e-4f);
        }

        // Clamping check on extreme float values
        std::vector<float> clipIn(n);
        std::vector<int16_t> clipPcm(n);
        for (size_t i = 0; i < n; ++i) {
            clipIn[i] = (i % 2 == 0) ? 1.75f : -1.75f;
        }
        dsp::EncodeFloatToInt16(clipIn.data(), clipPcm.data(), n, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            const int16_t expPcm = (i % 2 == 0) ? 32767 : -32767;
            SM_CHECK(clipPcm[i] == expPcm);
        }

        // MultiplyBuffer & AccumulateBuffer & AccumulateScaledBuffer
        std::vector<float> bufA(n, 0.5f);
        dsp::MultiplyBuffer(bufA.data(), 0.25f, n);
        for (float v : bufA) {
            SM_CHECK(std::abs(v - 0.125f) < 1e-6f);
        }
        std::vector<float> bufB(n, 0.4f);
        dsp::AccumulateBuffer(bufA.data(), bufB.data(), n);
        for (float v : bufA) {
            SM_CHECK(std::abs(v - 0.525f) < 1e-6f);
        }
        dsp::AccumulateScaledBuffer(bufA.data(), bufB.data(), 0.5f, n);
        for (float v : bufA) {
            SM_CHECK(std::abs(v - 0.725f) < 1e-6f);
        }

        // SoftLimitCopy & SoftLimitScaledCopy (<=0.92 fast pass + >0.92 soft limit)
        std::vector<float> slSrc(n);
        std::vector<float> slDst(n);
        for (size_t i = 0; i < n; ++i) {
            slSrc[i] = (i % 5 == 0) ? 1.4f : -0.5f;
        }
        dsp::SoftLimitCopy(slDst.data(), slSrc.data(), n);
        for (size_t i = 0; i < n; ++i) {
            SM_CHECK(std::abs(slDst[i] - dsp::SoftLimit(slSrc[i])) < 1e-6f);
        }
        dsp::SoftLimitScaledCopy(slDst.data(), slSrc.data(), 0.8f, n);
        for (size_t i = 0; i < n; ++i) {
            SM_CHECK(std::abs(slDst[i] - dsp::SoftLimit(slSrc[i] * 0.8f)) < 1e-6f);
        }

        // IsBufferSilent (-0.0f counts silent; 1e-4f does not)
        std::vector<float> sil(n, -0.0f);
        SM_CHECK(dsp::IsBufferSilent(sil.data(), n));
        sil[n - 1] = 1.0e-4f;
        SM_CHECK(!dsp::IsBufferSilent(sil.data(), n));
    }

    // Mono -> Stereo SSE2 conversion tail parity
    std::vector<float> monoIn = {0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f, 0.7f};
    std::vector<float> stereoOut(monoIn.size() * 2, 0.0f);
    dsp::ConvertToStereoFloat(monoIn.data(), 1, stereoOut.data(), monoIn.size());
    for (size_t i = 0; i < monoIn.size(); ++i) {
        SM_CHECK(stereoOut[i * 2] == monoIn[i]);
        SM_CHECK(stereoOut[i * 2 + 1] == monoIn[i]);
    }

    // AdaptiveResampler short-chunk (< 4 frames) bypass & AdvanceSilent parity
    AdaptiveResampler rBypass;
    rBypass.Configure(48000, 48000, 1024);
    SM_CHECK(rBypass.IsHistorySilent());
    SM_CHECK(rBypass.IsBypass());

    std::vector<float> seqIn = {
        0.1f, -0.1f,
        0.2f, -0.2f,
        0.3f, -0.3f,
        0.4f, -0.4f,
        0.5f, -0.5f,
        0.6f, -0.6f,
        0.7f, -0.7f,
        0.8f, -0.8f,
        0.9f, -0.9f,
        1.0f, -1.0f
    };
    const size_t chunkSizes[] = {1, 2, 3, 4};
    size_t pos = 0;
    std::vector<float> streamedOut;
    for (size_t c : chunkSizes) {
        std::vector<float> tmp(c * 2);
        const size_t got = rBypass.ProcessStereo(seqIn.data() + pos * 2, c, tmp.data(), c);
        SM_CHECK(got == c);
        streamedOut.insert(streamedOut.end(), tmp.begin(), tmp.end());
        pos += c;
    }
    SM_CHECK(!rBypass.IsHistorySilent());
    // Exact 2-frame group delay alignment: [0,0], [0,0], seqIn[0..7]
    SM_CHECK(streamedOut[0] == 0.0f && streamedOut[2] == 0.0f);
    for (size_t f = 2; f < pos; ++f) {
        SM_CHECK(std::abs(streamedOut[f * 2] - seqIn[(f - 2) * 2]) < 1e-6f);
        SM_CHECK(std::abs(streamedOut[f * 2 + 1] - seqIn[(f - 2) * 2 + 1]) < 1e-6f);
    }
    rBypass.AdvanceSilent(2);
    SM_CHECK(!rBypass.IsHistorySilent());
    rBypass.AdvanceSilent(2);
    SM_CHECK(rBypass.IsHistorySilent());

    std::cout << "[PASS] TestSimdDspAndResamplerBypassParity\n";
}

} // namespace

int main() {
    dsp::EnableAudioThreadDenormalFlush();
    TestDbConversions();
    TestRingBufferSpscConcurrency();
    TestAdaptiveResampler441To48();
    TestFourInputsTwoIndependentOutputsAndSoloMute();
    TestLongRunStressStability();
    TestPerOutputRoutingMatrix();
    TestUac1DescriptorsAndAudioLoopback();
    TestUsbipCodecAndIsoTimeline();
    TestResamplerContinuousExactFrames();
    TestFastPathAndZeroAllocParity();
    TestSimdDspAndResamplerBypassParity();
    std::cout << "All ScamMixer C++20 Core Tests PASSED.\n";
    return 0;
}
