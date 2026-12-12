/**
 * @file CApiAudio.cpp
 * @brief The C API of projectM-4/audio.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <Audio/AudioConstants.hpp>

#include <projectM-4/audio.h>

using namespace libprojectM::CApi;

unsigned int projectm_pcm_get_max_samples()
{
    return CApiGuard(__func__, 0, [&]() -> unsigned int {
        return libprojectM::Audio::AudioBufferSamples;
    });
}
template<class BufferType>
static auto PcmAdd(projectm_handle instance, const BufferType* samples, unsigned int count, projectm_channels channels) -> void
{
    if (count > 0)
    {
        Required(samples, "samples");
    }
    Instance(instance).PCM().Add(samples, channels, count);
}
auto projectm_pcm_add_float(projectm_handle instance, const float* samples, unsigned int count, projectm_channels channels) -> void
{
    CApiGuard(__func__, [&] {
        PcmAdd(instance, samples, count, channels);
    });
}
auto projectm_pcm_add_int16(projectm_handle instance, const int16_t* samples, unsigned int count, projectm_channels channels) -> void
{
    CApiGuard(__func__, [&] {
        PcmAdd(instance, samples, count, channels);
    });
}
auto projectm_pcm_add_uint8(projectm_handle instance, const uint8_t* samples, unsigned int count, projectm_channels channels) -> void
{
    CApiGuard(__func__, [&] {
        PcmAdd(instance, samples, count, channels);
    });
}
