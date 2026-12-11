/**
 * @file CApiParameters.cpp
 * @brief The C API of projectM-4/parameters.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/parameters.h>

using namespace libprojectM::CApi;

void projectm_set_texture_search_paths(projectm_handle instance,
                                       const char** texture_search_paths,
                                       size_t count)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        std::vector<std::string> texturePaths;

        for (size_t index = 0; index < count; index++)
        {
            texturePaths.emplace_back(Required(Required(texture_search_paths, "texture_search_paths")[index], "texture search path"));
        }

        projectMInstance->SetTexturePaths(texturePaths);
    });
}
void projectm_set_frame_time(projectm_handle instance, double seconds_since_first_frame)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetFrameTime(seconds_since_first_frame);
    });
}
double projectm_get_last_frame_time(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->GetFrameTime();
    });
}
void projectm_set_beat_sensitivity(projectm_handle instance, float sensitivity)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetBeatSensitivity(sensitivity);
    });
}
float projectm_get_beat_sensitivity(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->GetBeatSensitivity();
    });
}
double projectm_get_hard_cut_duration(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->HardCutDuration();
    });
}
void projectm_set_hard_cut_duration(projectm_handle instance, double seconds)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetHardCutDuration(seconds);
    });
}
bool projectm_get_hard_cut_enabled(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->HardCutEnabled();
    });
}
void projectm_set_hard_cut_enabled(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetHardCutEnabled(enabled);
    });
}
float projectm_get_hard_cut_sensitivity(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->HardCutSensitivity();
    });
}
void projectm_set_hard_cut_sensitivity(projectm_handle instance, float sensitivity)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetHardCutSensitivity(sensitivity);
    });
}
double projectm_get_soft_cut_duration(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->SoftCutDuration();
    });
}
void projectm_set_soft_cut_duration(projectm_handle instance, double seconds)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetSoftCutDuration(seconds);
    });
}
double projectm_get_preset_duration(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->PresetDuration();
    });
}
void projectm_set_preset_duration(projectm_handle instance, double seconds)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetPresetDuration(seconds);
    });
}
void projectm_get_mesh_size(projectm_handle instance, size_t* width, size_t* height)
{
    CApiGuard(__func__, [&] {
        uint32_t w, h;
        auto* projectMInstance = &Instance(instance);
        projectMInstance->MeshSize(w, h);
        if (width != nullptr)
        {
            *width = static_cast<size_t>(w);
        }
        if (height != nullptr)
        {
            *height = static_cast<size_t>(h);
        }
    });
}
void projectm_set_texel_offset(projectm_handle instance, float offset_X, float offset_y)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetTexelOffsets(offset_X, offset_y);
    });
}
void projectm_get_texel_offset(projectm_handle instance, float* offset_X, float* offset_y)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        float x{};
        float y{};
        projectMInstance->TexelOffsets(x, y);
        if (offset_X != nullptr)
        {
            *offset_X = x;
        }
        if (offset_y != nullptr)
        {
            *offset_y = y;
        }
    });
}
void projectm_set_mesh_size(projectm_handle instance, size_t width, size_t height)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetMeshSize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    });
}
void projectm_set_max_blur_level(projectm_handle instance, int32_t max_level)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetMaxBlurLevel(max_level);
    });
}
int32_t projectm_get_max_blur_level(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> int32_t {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->MaxBlurLevel();
    });
}
void projectm_set_blur_resolution_scale(projectm_handle instance, float scale)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetBlurResolutionScale(scale);
    });
}
float projectm_get_blur_resolution_scale(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->BlurResolutionScale();
    });
}
int32_t projectm_get_fps(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> int32_t {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->TargetFramesPerSecond();
    });
}
void projectm_set_fps(projectm_handle instance, int32_t fps)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetTargetFramesPerSecond(fps);
    });
}
void projectm_set_aspect_correction(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetAspectCorrection(enabled);
    });
}
bool projectm_get_aspect_correction(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->AspectCorrection();
    });
}
void projectm_set_easter_egg(projectm_handle instance, float value)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetEasterEgg(value);
    });
}
float projectm_get_easter_egg(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->EasterEgg();
    });
}
bool projectm_get_preset_locked(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->PresetLocked();
    });
}
void projectm_set_preset_locked(projectm_handle instance, bool lock)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetPresetLocked(lock);
    });
}
void projectm_get_window_size(projectm_handle instance, size_t* width, size_t* height)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        if (width != nullptr)
        {
            *width = static_cast<size_t>(projectMInstance->WindowWidth());
        }
        if (height != nullptr)
        {
            *height = static_cast<size_t>(projectMInstance->WindowHeight());
        }
    });
}
void projectm_set_window_size(projectm_handle instance, size_t width, size_t height)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetWindowSize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    });
}
void projectm_set_preset_start_clean(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetPresetStartClean(enabled);
    });
}
bool projectm_get_preset_start_clean(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->PresetStartClean();
    });
}
void projectm_set_transparency_mode(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetTransparencyMode(enabled);
    });
}
bool projectm_get_transparency_mode(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->TransparencyMode();
    });
}
void projectm_set_transparency_threshold(projectm_handle instance, float threshold)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetTransparencyThreshold(threshold);
    });
}
float projectm_get_transparency_threshold(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->TransparencyThreshold();
    });
}
void projectm_set_flash_limit_enabled(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetFlashLimitEnabled(enabled);
    });
}
bool projectm_get_flash_limit_enabled(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->FlashLimitEnabled();
    });
}
void projectm_set_flash_limit_threshold(projectm_handle instance, float threshold)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetFlashLimitThreshold(threshold);
    });
}
float projectm_get_flash_limit_threshold(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->FlashLimitThreshold();
    });
}
uint32_t projectm_get_flash_limit_clamped_frames(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> uint32_t {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->FlashLimitClampedFrames();
    });
}
