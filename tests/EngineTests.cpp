#include "scammixer/AdaptiveResampler.h"
#include "scammixer/DspUtils.h"
#include "scammixer/LockFreeRingBuffer.h"
#include "scammixer/MixerCore.h"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

using namespace scammixer;

namespace {

constexpr float kPi = 3.14159265358979323846f;

void TestDbConversions() {
    assert(std::abs(dsp::DbToLinear(0.0f) - 1.0f) < 1e-5f);
    assert(std::abs(dsp::DbToLinear(6.0f) - 1.9952623f) < 1e-4f);
    assert(dsp::DbToLinear(-60.0f) == 0.0f);
    assert(std::abs(dsp::LinearToDb(1.0f)) < 1e-4f);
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
            assert(out[i * 2] == expected);
            assert(out[i * 2 + 1] == -expected);
        }
        received += popped;
    }

    producer.join();
    assert(producerDone.load());
    assert(rb.AvailableReadFrames() == 0);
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
    assert(produced >= 478 && produced <= 482);
    const auto stats = dsp::ComputeStereoMeter(out.data(), produced);
    assert(stats.peakLeft > 0.90f && stats.peakLeft <= 1.05f);
    std::cout << "[PASS] TestAdaptiveResampler441To48 (produced=" << produced << " frames)\n";
}

void TestFourInputsTwoIndependentOutputsAndSoloMute() {
    MixerCore mixer;
    mixer.Configure(48000, 256);

    // Enable all 4 inputs (3 HW + 1 Virtual) and both outputs
    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        mixer.SetInputEnabled(i, true);
        mixer.SetInputGainDb(i, -6.0f); // ~0.501 linear -> safe headroom for 4 signals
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
        assert(mixer.PushInputFrames(ch, buf.data(), 256) == 256);
    }

    mixer.ProcessBlock(256);

    std::vector<float> hwOut(256 * 2);
    std::vector<float> virtOut(256 * 2);
    assert(mixer.PopOutputFrames(0, hwOut.data(), 256) == 256);
    assert(mixer.PopOutputFrames(1, virtOut.data(), 256) == 256);

    for (size_t i = 0; i < 256 * 2; ++i) {
        assert(std::abs(hwOut[i] - virtOut[i]) < 1e-6f);
    }
    assert(mixer.Telemetry().outputMeters[0].peakLeft > 0.1f);
    assert(mixer.Telemetry().outputMeters[1].peakLeft > 0.1f);

    // Test independent disabling: turn off HW Output (0), keep ScamMixer Out (1) active
    mixer.SetOutputEnabled(0, false);
    for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
        std::fill(buf.begin(), buf.end(), 0.25f);
        mixer.PushInputFrames(ch, buf.data(), 256);
    }
    mixer.ProcessBlock(256);
    assert(mixer.OutputAvailableFrames(0) == 0);
    assert(mixer.OutputAvailableFrames(1) == 256);
    assert(mixer.PopOutputFrames(1, virtOut.data(), 256) == 256);
    assert(mixer.Telemetry().outputMeters[1].peakLeft > 0.1f);

    // Test Solo: solo channel 3 (ScamMixer Input), push silence on ch3 and signal on ch0..2
    mixer.SetOutputEnabled(0, true);
    mixer.SetInputSolo(3, true);
    for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
        std::fill(buf.begin(), buf.end(), (ch == 3) ? 0.0f : 0.4f);
        mixer.PushInputFrames(ch, buf.data(), 256);
    }
    // Run a few blocks so 5ms gain smoother settles to zero on non-soloed channels
    for (int iter = 0; iter < 5; ++iter) {
        for (uint32_t ch = 0; ch < kTotalInputs; ++ch) {
            std::fill(buf.begin(), buf.end(), (ch == 3) ? 0.0f : 0.4f);
            mixer.PushInputFrames(ch, buf.data(), 256);
        }
        mixer.ProcessBlock(256);
        mixer.PopOutputFrames(0, hwOut.data(), 256);
        mixer.PopOutputFrames(1, virtOut.data(), 256);
    }
    assert(mixer.Telemetry().outputMeters[0].peakLeft < 0.02f);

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
    assert(mixer.Telemetry().xrunCount.load() == 0);
    std::cout << "[PASS] TestLongRunStressStability (100,000 blocks, 0 xruns)\n";
}

} // namespace

int main() {
    TestDbConversions();
    TestRingBufferSpscConcurrency();
    TestAdaptiveResampler441To48();
    TestFourInputsTwoIndependentOutputsAndSoloMute();
    TestLongRunStressStability();
    std::cout << "All ScamMixer C++20 Core Tests PASSED.\n";
    return 0;
}
