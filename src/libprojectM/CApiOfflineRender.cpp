/**
 * @file CApiOfflineRender.cpp
 * @brief The C API of projectM-4/offline_render.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/offline_render.h>

using namespace libprojectM::CApi;

bool projectm_render_offline_frame(projectm_handle instance, const float* samples, unsigned int sample_count, double frame_time, uint32_t framebuffer_object)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).RenderOfflineFrame(samples, sample_count, frame_time, framebuffer_object);
    });
}
