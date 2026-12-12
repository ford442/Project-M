/**
 * @file HostKitAudio.cpp
 * @brief projectm_host_audio_*(): host audio, any rate and layout, into the engine.
 */
#include "Resampler.hpp"
#include "SpscRing.hpp"

#include <projectM-4/audio.h>
#include <projectM-4/host_kit.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <new>
#include <type_traits>
#include <vector>

using libprojectM::HostKit::Resampler;
using libprojectM::HostKit::SpscStereoRing;

struct projectm_host_audio {
    projectm_host_audio(uint32_t inputRate, uint32_t channelCount, uint32_t outputRate)
        : channels(channelCount)
        , resampler(inputRate, outputRate)
        , ring(outputRate) // One second.
        , stereo(Resampler::MaxInputFrames * 2)
        , resampled(resampler.MaxOutputFrames() * 2)
        , feedScratch(FeedChunkFrames * 2)
    {
    }

    static constexpr size_t FeedChunkFrames = 1024;

    uint32_t channels;
    Resampler resampler; //!< Producer-owned.
    SpscStereoRing ring;
    std::vector<float> stereo;      //!< Producer scratch: one block converted to stereo float.
    std::vector<float> resampled;   //!< Producer scratch: that block resampled.
    std::vector<float> feedScratch; //!< Consumer scratch.
    std::atomic<uint64_t> overflows{0};
};

namespace {

template<typename Sample>
auto ToFloat(Sample value) -> float
{
    if constexpr (std::is_same_v<Sample, int16_t>)
    {
        return static_cast<float>(value) * (1.0f / 32768.0f);
    }
    else
    {
        return static_cast<float>(value);
    }
}

/// Reads frame @a index of channel @a channel from interleaved or planar input.
template<typename Sample>
struct Interleaved {
    const Sample* samples;
    uint32_t channels;
    auto operator()(size_t index, uint32_t channel) const -> float
    {
        return ToFloat(samples[index * channels + channel]);
    }
};

template<typename Sample>
struct Planar {
    const void* const* planes;
    auto operator()(size_t index, uint32_t channel) const -> float
    {
        return ToFloat(static_cast<const Sample*>(planes[channel])[index]);
    }
};

template<typename Reader>
auto Push(projectm_host_audio& audio, const Reader& read, uint32_t frames) -> uint32_t
{
    const uint32_t right = audio.channels > 1 ? 1 : 0;
    uint32_t taken = 0;
    while (taken < frames)
    {
        const auto block = static_cast<uint32_t>(std::min<size_t>(frames - taken, Resampler::MaxInputFrames));
        // Only take a block whose output is sure to fit, so the resampler never runs ahead of the ring.
        const size_t space = audio.ring.Capacity() - audio.ring.Available();
        if (space < audio.resampler.MaxOutputFrames())
        {
            audio.overflows.fetch_add(frames - taken, std::memory_order_relaxed);
            break;
        }
        for (uint32_t i = 0; i < block; i++)
        {
            audio.stereo[static_cast<size_t>(i) * 2] = read(taken + i, 0);
            audio.stereo[static_cast<size_t>(i) * 2 + 1] = read(taken + i, right);
        }
        const size_t produced = audio.resampler.Process(audio.stereo.data(), block, audio.resampled.data());
        audio.ring.Write(audio.resampled.data(), produced);
        taken += block;
    }
    return taken;
}

} // namespace

projectm_host_audio* projectm_host_audio_create(uint32_t input_rate, uint32_t channels, uint32_t output_rate)
{
    if (output_rate == 0)
    {
        output_rate = PROJECTM_HOST_ENGINE_SAMPLE_RATE;
    }
    if (input_rate < 1000 || input_rate > 768000 || output_rate < 8000 || output_rate > 192000 || channels < 1 || channels > 64)
    {
        return nullptr;
    }
    try
    {
        return new projectm_host_audio(input_rate, channels, output_rate);
    }
    catch (...)
    {
        return nullptr;
    }
}

void projectm_host_audio_destroy(projectm_host_audio* audio)
{
    delete audio;
}

uint32_t projectm_host_audio_push_interleaved(projectm_host_audio* audio, const void* samples,
                                              projectm_host_sample_format format, uint32_t frames)
{
    if (audio == nullptr || samples == nullptr || frames == 0)
    {
        return 0;
    }
    switch (format)
    {
        case PROJECTM_HOST_SAMPLE_FLOAT32:
            return Push(*audio, Interleaved<float>{static_cast<const float*>(samples), audio->channels}, frames);
        case PROJECTM_HOST_SAMPLE_INT16:
            return Push(*audio, Interleaved<int16_t>{static_cast<const int16_t*>(samples), audio->channels}, frames);
    }
    return 0;
}

uint32_t projectm_host_audio_push_planar(projectm_host_audio* audio, const void* const* planes,
                                         projectm_host_sample_format format, uint32_t frames)
{
    if (audio == nullptr || planes == nullptr || frames == 0)
    {
        return 0;
    }
    const uint32_t used = audio->channels > 1 ? 2 : 1;
    for (uint32_t channel = 0; channel < used; channel++)
    {
        if (planes[channel] == nullptr)
        {
            return 0;
        }
    }
    switch (format)
    {
        case PROJECTM_HOST_SAMPLE_FLOAT32:
            return Push(*audio, Planar<float>{planes}, frames);
        case PROJECTM_HOST_SAMPLE_INT16:
            return Push(*audio, Planar<int16_t>{planes}, frames);
    }
    return 0;
}

uint32_t projectm_host_audio_available(const projectm_host_audio* audio)
{
    return audio == nullptr ? 0 : static_cast<uint32_t>(audio->ring.Available());
}

uint32_t projectm_host_audio_feed(projectm_host_audio* audio, projectm_handle instance)
{
    if (audio == nullptr || instance == nullptr)
    {
        return 0;
    }
    uint32_t total = 0;
    while (true)
    {
        const size_t count = audio->ring.Read(audio->feedScratch.data(), projectm_host_audio::FeedChunkFrames);
        if (count == 0)
        {
            break;
        }
        projectm_pcm_add_float(instance, audio->feedScratch.data(), static_cast<unsigned int>(count), PROJECTM_STEREO);
        total += static_cast<uint32_t>(count);
    }
    return total;
}

uint32_t projectm_host_audio_read(projectm_host_audio* audio, float* out, uint32_t max_frames)
{
    if (audio == nullptr || out == nullptr)
    {
        return 0;
    }
    return static_cast<uint32_t>(audio->ring.Read(out, max_frames));
}

uint64_t projectm_host_audio_overflows(const projectm_host_audio* audio)
{
    return audio == nullptr ? 0 : audio->overflows.load(std::memory_order_relaxed);
}
