/**
 * @file CApiPresetExtensions.cpp
 * @brief The C API of projectM-4/preset_extensions.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include "Preset.hpp"

#include <projectM-4/preset_extensions.h>

#include <algorithm>
#include <cstring>

using namespace libprojectM::CApi;

bool projectm_get_extension_stats(projectm_handle instance, projectm_extension_stats* stats)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        const auto& projectMInstance = Instance(instance);
        if (stats == nullptr || stats->struct_size == 0)
        {
            return false;
        }

        const auto used = projectMInstance.ExtensionStats();
        projectm_extension_stats result{};
        result.struct_size = stats->struct_size;
        result.feedback_buffers = static_cast<uint32_t>(used.feedbackBuffers);
        result.feedback_bytes = used.feedbackBytes;
        result.raymarch_width = static_cast<uint32_t>(used.raymarchWidth);
        result.raymarch_height = static_cast<uint32_t>(used.raymarchHeight);
        result.raymarch_steps = static_cast<uint32_t>(used.raymarchSteps);
        result.particles = static_cast<uint32_t>(used.particles);
        result.particles_on_gpu = static_cast<uint32_t>(used.particlesOnGpu);
        result.mesh_triangles = static_cast<uint32_t>(used.meshTriangles);

        // A caller compiled against an older header has a shorter struct.
        std::memcpy(stats, &result, std::min<size_t>(stats->struct_size, sizeof(result)));
        return true;
    });
}
void projectm_set_max_feedback_buffers(projectm_handle instance, int32_t count)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetMaxFeedbackBuffers(count);
    });
}
int32_t projectm_get_max_feedback_buffers(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> int32_t {
        return Instance(instance).MaxFeedbackBuffers();
    });
}
void projectm_set_raymarch_resolution_scale(projectm_handle instance, float scale)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetRaymarchResolutionScale(scale);
    });
}
float projectm_get_raymarch_resolution_scale(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        return Instance(instance).RaymarchResolutionScale();
    });
}
