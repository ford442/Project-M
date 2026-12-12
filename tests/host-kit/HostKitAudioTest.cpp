/**
 * @file HostKitAudioTest.cpp
 * @brief projectm_host_audio_*(): resampler accuracy and alias rejection, layouts and formats,
 *        overflow, and a producer and consumer on two threads. No GL needed.
 */
#include <projectM-4/host_kit.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <thread>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

using AudioPtr = std::unique_ptr<projectm_host_audio, decltype(&projectm_host_audio_destroy)>;

auto MakeAudio(uint32_t inputRate, uint32_t channels, uint32_t outputRate = 0) -> AudioPtr
{
    return {projectm_host_audio_create(inputRate, channels, outputRate), &projectm_host_audio_destroy};
}

/// Pushes @a seconds of a stereo sine at @a frequency in host-sized blocks and returns every
/// output frame (interleaved).
auto ResampleSine(uint32_t inputRate, double frequency, double seconds, float amplitude = 0.5f) -> std::vector<float>
{
    auto audio = MakeAudio(inputRate, 2);
    EXPECT_NE(audio, nullptr);
    const auto frames = static_cast<size_t>(seconds * inputRate);
    std::vector<float> input(frames * 2);
    for (size_t i = 0; i < frames; i++)
    {
        input[i * 2] = amplitude * static_cast<float>(std::sin(2.0 * kPi * frequency * static_cast<double>(i) / inputRate));
        input[i * 2 + 1] = -input[i * 2];
    }
    std::vector<float> output;
    std::vector<float> chunk(8192 * 2);
    size_t position = 0;
    while (position < frames)
    {
        const auto block = static_cast<uint32_t>(std::min<size_t>(480, frames - position));
        EXPECT_EQ(projectm_host_audio_push_interleaved(audio.get(), &input[position * 2], PROJECTM_HOST_SAMPLE_FLOAT32, block), block);
        position += block;
        const uint32_t got = projectm_host_audio_read(audio.get(), chunk.data(), 8192);
        output.insert(output.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got) * 2);
    }
    return output;
}

/// Signal-to-error ratio in dB of channel 0 of @a output against the ideal sine at 44.1 kHz,
/// skipping the filter's start-up and the tail still in its history.
auto SineSnrDb(const std::vector<float>& output, double frequency, float amplitude = 0.5f) -> double
{
    const size_t frames = output.size() / 2;
    double signal = 0.0;
    double error = 0.0;
    for (size_t i = 2000; i + 2000 < frames; i++)
    {
        const double ideal = amplitude * std::sin(2.0 * kPi * frequency * static_cast<double>(i) / PROJECTM_HOST_ENGINE_SAMPLE_RATE);
        signal += ideal * ideal;
        error += (output[i * 2] - ideal) * (output[i * 2] - ideal);
        // The right channel is the negated left one; check it stays a channel of its own.
        EXPECT_NEAR(output[i * 2 + 1], -output[i * 2], 1e-6) << "frame " << i;
    }
    return 10.0 * std::log10(signal / std::max(error, 1e-30));
}

} // namespace

TEST(HostKitAudio, CreateRejectsOutOfRangeArguments)
{
    EXPECT_EQ(projectm_host_audio_create(999, 2, 0), nullptr);
    EXPECT_EQ(projectm_host_audio_create(800000, 2, 0), nullptr);
    EXPECT_EQ(projectm_host_audio_create(48000, 0, 0), nullptr);
    EXPECT_EQ(projectm_host_audio_create(48000, 65, 0), nullptr);
    EXPECT_EQ(projectm_host_audio_create(48000, 2, 7999), nullptr);
    projectm_host_audio_destroy(nullptr);
    EXPECT_EQ(projectm_host_audio_push_interleaved(nullptr, nullptr, PROJECTM_HOST_SAMPLE_FLOAT32, 1), 0U);
    EXPECT_EQ(projectm_host_audio_read(nullptr, nullptr, 1), 0U);
    EXPECT_EQ(projectm_host_audio_feed(nullptr, nullptr), 0U);
    EXPECT_EQ(projectm_host_audio_available(nullptr), 0U);
    EXPECT_EQ(projectm_host_audio_overflows(nullptr), 0U);
}

// The resampler's accuracy: a 1 kHz sine converted from common host rates matches the ideal
// 44.1 kHz sine to better than 85 dB, and so does a 15 kHz one (near the top of the pass
// band). Output time 0 is input time 0: there is no delay to compensate. (Measured 2026-12:
// 91-137 dB, aliases -90 to -108 dB; docs/HOST_KIT.md.)
TEST(HostKitAudio, ResamplerReproducesASineFromEveryCommonRate)
{
    for (const uint32_t rate : {8000U, 22050U, 32000U, 44100U, 48000U, 88200U, 96000U, 192000U})
    {
        const auto output = ResampleSine(rate, 1000.0, 1.0);
        // Everything but the last half kernel (32 input samples, waiting for input after it).
        const double ratio = static_cast<double>(PROJECTM_HOST_ENGINE_SAMPLE_RATE) / rate;
        const double withheld = rate == PROJECTM_HOST_ENGINE_SAMPLE_RATE ? 0.0 : 32.0 * std::max(1.0, ratio);
        EXPECT_NEAR(static_cast<double>(output.size() / 2), PROJECTM_HOST_ENGINE_SAMPLE_RATE - withheld, 3.0) << rate << " Hz";
        EXPECT_GT(SineSnrDb(output, 1000.0), 85.0) << rate << " Hz";
        if (rate >= 44100)
        {
            EXPECT_GT(SineSnrDb(ResampleSine(rate, 15000.0, 0.5), 15000.0), 85.0) << rate << " Hz, 15 kHz";
        }
    }
}

// Content above the output's Nyquist frequency must not fold back into the audible band.
TEST(HostKitAudio, ResamplerRejectsAliases)
{
    for (const auto& [rate, frequency] : {std::pair<uint32_t, double>{96000, 30000.0}, {48000, 23000.0}, {192000, 60000.0}})
    {
        const auto output = ResampleSine(rate, frequency, 0.5, 0.9f);
        double energy = 0.0;
        size_t count = 0;
        for (size_t i = 2000; i + 2000 < output.size() / 2; i++)
        {
            energy += static_cast<double>(output[i * 2]) * output[i * 2];
            count++;
        }
        const double rmsDb = 20.0 * std::log10(std::sqrt(energy / static_cast<double>(count)) / (0.9 / std::sqrt(2.0)) + 1e-30);
        EXPECT_LT(rmsDb, -80.0) << frequency << " Hz at " << rate << " Hz";
    }
}

TEST(HostKitAudio, LayoutsAndFormatsAgree)
{
    constexpr uint32_t frames = 2000;
    std::vector<float> interleaved(frames * 4);
    std::vector<int16_t> interleaved16(frames * 4);
    std::vector<std::vector<float>> planes(4, std::vector<float>(frames));
    std::vector<std::vector<int16_t>> planes16(4, std::vector<int16_t>(frames));
    for (uint32_t i = 0; i < frames; i++)
    {
        for (uint32_t channel = 0; channel < 4; channel++)
        {
            const auto value = static_cast<int16_t>(std::lround(8000.0 * std::sin(0.01 * i * (channel + 1))));
            interleaved16[i * 4 + channel] = value;
            planes16[channel][i] = value;
            interleaved[i * 4 + channel] = static_cast<float>(value) / 32768.0f;
            planes[channel][i] = interleaved[i * 4 + channel];
        }
    }
    const void* planePointers[4] = {planes[0].data(), planes[1].data(), planes[2].data(), planes[3].data()};
    const void* plane16Pointers[4] = {planes16[0].data(), planes16[1].data(), planes16[2].data(), planes16[3].data()};

    auto run = [&](auto push) {
        auto audio = MakeAudio(48000, 4);
        EXPECT_EQ(push(audio.get()), frames);
        std::vector<float> out(frames * 2);
        out.resize(projectm_host_audio_read(audio.get(), out.data(), frames) * 2);
        return out;
    };
    const auto a = run([&](projectm_host_audio* audio) { return projectm_host_audio_push_interleaved(audio, interleaved.data(), PROJECTM_HOST_SAMPLE_FLOAT32, frames); });
    const auto b = run([&](projectm_host_audio* audio) { return projectm_host_audio_push_planar(audio, planePointers, PROJECTM_HOST_SAMPLE_FLOAT32, frames); });
    const auto c = run([&](projectm_host_audio* audio) { return projectm_host_audio_push_interleaved(audio, interleaved16.data(), PROJECTM_HOST_SAMPLE_INT16, frames); });
    const auto d = run([&](projectm_host_audio* audio) { return projectm_host_audio_push_planar(audio, plane16Pointers, PROJECTM_HOST_SAMPLE_INT16, frames); });
    ASSERT_FALSE(a.empty());
    EXPECT_EQ(a, b);
    EXPECT_EQ(a, c);
    EXPECT_EQ(a, d);

    // Channels 2 and 3 are dropped: the same audio with only the front pair gives the same output.
    std::vector<float> front(frames * 2);
    for (uint32_t i = 0; i < frames; i++)
    {
        front[i * 2] = interleaved[i * 4];
        front[i * 2 + 1] = interleaved[i * 4 + 1];
    }
    auto stereo = MakeAudio(48000, 2);
    ASSERT_EQ(projectm_host_audio_push_interleaved(stereo.get(), front.data(), PROJECTM_HOST_SAMPLE_FLOAT32, frames), frames);
    std::vector<float> e(frames * 2);
    e.resize(projectm_host_audio_read(stereo.get(), e.data(), frames) * 2);
    EXPECT_EQ(a, e);

    // Mono goes to both channels.
    auto mono = MakeAudio(44100, 1);
    std::vector<float> monoSamples{0.25f, -0.5f, 0.75f};
    ASSERT_EQ(projectm_host_audio_push_interleaved(mono.get(), monoSamples.data(), PROJECTM_HOST_SAMPLE_FLOAT32, 3), 3U);
    std::vector<float> monoOut(6);
    ASSERT_EQ(projectm_host_audio_read(mono.get(), monoOut.data(), 3), 3U) << "equal rates pass straight through";
    EXPECT_EQ(monoOut, (std::vector<float>{0.25f, 0.25f, -0.5f, -0.5f, 0.75f, 0.75f}));

    const void* missing[2] = {planes[0].data(), nullptr};
    EXPECT_EQ(projectm_host_audio_push_planar(stereo.get(), missing, PROJECTM_HOST_SAMPLE_FLOAT32, frames), 0U);
    EXPECT_EQ(projectm_host_audio_push_interleaved(stereo.get(), front.data(), static_cast<projectm_host_sample_format>(7), frames), 0U);
}

// A consumer that stops reading costs the producer nothing: after a second the newest audio
// is dropped and counted, push returns at once, and nothing that was accepted is lost.
TEST(HostKitAudio, OverflowDropsAndCounts)
{
    auto audio = MakeAudio(44100, 2);
    std::vector<float> block(441 * 2, 0.1f);
    uint64_t accepted = 0;
    for (int i = 0; i < 200; i++) // 2 s
    {
        accepted += projectm_host_audio_push_interleaved(audio.get(), block.data(), PROJECTM_HOST_SAMPLE_FLOAT32, 441);
    }
    EXPECT_GE(accepted, 44100U - 1024U);
    EXPECT_LT(accepted, 88200U);
    EXPECT_EQ(projectm_host_audio_overflows(audio.get()), 88200U - accepted);
    EXPECT_EQ(projectm_host_audio_available(audio.get()), accepted);
}

// The audio thread and the render thread at once: a ramp pushed in random block sizes on one
// thread arrives complete and in order on the other.
TEST(HostKitAudio, ProducerAndConsumerOnTwoThreads)
{
    auto audio = MakeAudio(44100, 2);
    constexpr uint32_t total = 441000; // 10 s
    std::atomic<bool> done{false};
    std::thread producer([&] {
        std::mt19937 random(5);
        std::uniform_int_distribution<uint32_t> size(1, 1024);
        std::vector<float> block(1024 * 2);
        uint32_t sent = 0;
        while (sent < total)
        {
            const uint32_t count = std::min(size(random), total - sent);
            for (uint32_t i = 0; i < count; i++)
            {
                block[i * 2] = static_cast<float>(sent + i);
                block[i * 2 + 1] = -static_cast<float>(sent + i);
            }
            const uint32_t taken = projectm_host_audio_push_interleaved(audio.get(), block.data(), PROJECTM_HOST_SAMPLE_FLOAT32, count);
            sent += taken;
            if (taken < count)
            {
                std::this_thread::yield();
            }
        }
        done = true;
    });

    std::vector<float> chunk(700 * 2);
    uint32_t received = 0;
    bool inOrder = true;
    while (received < total)
    {
        const uint32_t got = projectm_host_audio_read(audio.get(), chunk.data(), 700);
        for (uint32_t i = 0; i < got && inOrder; i++)
        {
            inOrder = chunk[i * 2] == static_cast<float>(received + i) && chunk[i * 2 + 1] == -static_cast<float>(received + i);
        }
        received += got;
        if (got == 0 && done && projectm_host_audio_available(audio.get()) == 0)
        {
            break;
        }
    }
    producer.join();
    EXPECT_TRUE(inOrder);
    // Overflowed frames were re-pushed by the producer, so everything arrives.
    EXPECT_EQ(received, total);
}
