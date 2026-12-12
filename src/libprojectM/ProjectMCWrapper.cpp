#include "ProjectMCWrapper.hpp"

#include "CApiGuard.hpp"

#include "EngineContext.hpp"
#include "Renderer/Platform/GladLoader.hpp"

#include <projectM-4/projectM.h>

#include <Logging.hpp>

#include <Renderer/Platform/GLResolver.hpp>

#include <RandomSeed.hpp>

#include <projectM-4/debug.h>
#include <projectM-4/render_opengl.h>

#include <exception>
#include <stdexcept>
#include <string>
#include <type_traits>

#include <cstring>
#include <sstream>

namespace libprojectM {

void projectMWrapper::PresetSwitchRequestedEvent(bool isHardCut) const
{
    if (m_presetSwitchRequestedEventCallback)
    {
        m_presetSwitchRequestedEventCallback(isHardCut, m_presetSwitchRequestedEventUserData);
    }
}

void projectMWrapper::PresetSwitchFailedEvent(const std::string& presetFilename,
                                              const std::string& failureMessage) const
{
    if (m_presetSwitchFailedEventCallback)
    {
        m_presetSwitchFailedEventCallback(presetFilename.c_str(),
                                          failureMessage.c_str(), m_presetSwitchFailedEventUserData);
    }
}

} // namespace libprojectM

using namespace libprojectM::CApi;

PROJECTM_EXPORT char* projectm_alloc_string(unsigned int length)
{
    try
    {
        return new char[length]{};
    }
    catch (...)
    {
        return nullptr;
    }
}
PROJECTM_EXPORT char* projectm_alloc_string_from_std_string(const std::string& str)
{
    auto pointer = projectm_alloc_string(static_cast<uint32_t>(str.length() + 1));
    if (pointer)
    {
        memcpy(pointer, str.c_str(), str.length());
    }
    return pointer;
}
void projectm_free_string(const char* str)
{
    CApiGuard(__func__, [&] {
        delete[] str;
    });
}
projectm_handle projectm_create()
{
    return CApiGuard(__func__, nullptr, [&]() -> projectm_handle {
        return projectm_create_with_opengl_load_proc(nullptr, nullptr);
    });
}
namespace {

auto CreateInstance(void* (*load_proc)(const char*, void*), void* user_data, std::optional<uint32_t> seed) -> projectm_handle
{
    using libprojectM::Logging;

    try
    {
        // Init resolver to discover gl function pointers (guarded internally, valid to call multiple times)
        // Note: only the initial load_proc will be used, parameters on subsequent calls are ignored
        if (!libprojectM::Renderer::Platform::GLResolver::Instance().Initialize(load_proc, user_data))
        {
            return nullptr;
        }

        // Check GL requirements and init GLAD (guarded internally, valid to call multiple times)
        if (!libprojectM::Renderer::Platform::GladLoader::Instance().Initialize())
        {
            return nullptr;
        }

        // create projectM
        auto* projectMInstance = new libprojectM::projectMWrapper(seed);
        return reinterpret_cast<projectm_handle>(projectMInstance);
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("projectm_create_with_opengl_load_proc caught exception:");
        LOG_ERROR(e.what());
        return nullptr;
    }
    catch (...)
    {
        LOG_ERROR("projectm_create_with_opengl_load_proc caught unknown exception");
        return nullptr;
    }
}

} // namespace
projectm_handle projectm_create_with_opengl_load_proc(void* (*load_proc)(const char*, void*), void* user_data)
{
    return CreateInstance(load_proc, user_data, std::nullopt);
}
projectm_handle projectm_create_seeded(uint32_t seed)
{
    return CreateInstance(nullptr, nullptr, seed);
}
void projectm_destroy(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        delete reinterpret_cast<libprojectM::projectMWrapper*>(instance);
    });
}
void projectm_load_preset_file(projectm_handle instance, const char* filename,
                               bool smooth_transition)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->LoadPresetFile(Required(filename, "filename"), smooth_transition);
    });
}
void projectm_load_preset_data(projectm_handle instance, const char* data,
                               bool smooth_transition)
{
    CApiGuard(__func__, [&] {
        std::stringstream presetDataStream(Required(data, "data"));
        auto* projectMInstance = &Instance(instance);
        projectMInstance->LoadPresetData(presetDataStream, smooth_transition);
    });
}
void projectm_set_preset_switch_requested_event_callback(projectm_handle instance,
                                                         projectm_preset_switch_requested_event callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->m_presetSwitchRequestedEventCallback = callback;
        projectMInstance->m_presetSwitchRequestedEventUserData = user_data;
    });
}
void projectm_set_preset_switch_failed_event_callback(projectm_handle instance,
                                                      projectm_preset_switch_failed_event callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->m_presetSwitchFailedEventCallback = callback;
        projectMInstance->m_presetSwitchFailedEventUserData = user_data;
    });
}
void projectm_set_texture_load_event_callback(projectm_handle instance,
                                              projectm_texture_load_event callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->m_textureLoadEventCallback = callback;
        projectMInstance->m_textureLoadEventUserData = user_data;

        if (callback != nullptr)
        {
            // Create a wrapper lambda that bridges C callback to C++ callback
            projectMInstance->SetTextureLoadCallback(
                [projectMInstance](const std::string& textureName, libprojectM::Renderer::TextureLoadData& data) {
                    if (projectMInstance->m_textureLoadEventCallback)
                    {
                        projectm_texture_load_data cData{};
                        projectMInstance->m_textureLoadEventCallback(
                            textureName.c_str(), &cData, projectMInstance->m_textureLoadEventUserData);

                        // Copy data from C structure to C++ structure
                        data.data = cData.data;
                        data.width = cData.width;
                        data.height = cData.height;
                        data.channels = cData.channels;
                        data.textureId = cData.texture_id;
                    }
                });
        }
        else
        {
            projectMInstance->SetTextureLoadCallback(nullptr);
        }
    });
}
void projectm_reset_textures(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->ResetTextures();
    });
}
void projectm_get_version_components(int* major, int* minor, int* patch)
{
    CApiGuard(__func__, [&] {
        if (major != nullptr)
        {
            *major = PROJECTM_VERSION_MAJOR;
        }
        if (minor != nullptr)
        {
            *minor = PROJECTM_VERSION_MINOR;
        }
        if (patch != nullptr)
        {
            *patch = PROJECTM_VERSION_PATCH;
        }
    });
}
char* projectm_get_version_string()
{
    return CApiGuard(__func__, nullptr, [&]() -> char* {
        auto versionLength = strlen(PROJECTM_VERSION_STRING);
        auto buffer = projectm_alloc_string(static_cast<uint32_t>(versionLength + 1));
        if (buffer != nullptr)
        {
            strncpy(buffer, PROJECTM_VERSION_STRING, versionLength + 1);
        }
        return buffer;
    });
}
char* projectm_get_vcs_version_string()
{
    return CApiGuard(__func__, nullptr, [&]() -> char* {
        auto versionLength = strlen(PROJECTM_VERSION_VCS);
        auto buffer = projectm_alloc_string(static_cast<uint32_t>(versionLength + 1));
        if (buffer != nullptr)
        {
            strncpy(buffer, PROJECTM_VERSION_VCS, versionLength + 1);
        }
        return buffer;
    });
}
void projectm_opengl_render_frame(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->RenderFrame();
    });
}
void projectm_opengl_render_frame_fbo(projectm_handle instance, uint32_t framebuffer_object_id)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->RenderFrame(framebuffer_object_id);
    });
}
void projectm_opengl_burn_texture(projectm_handle instance, uint32_t texture, int left, int top, int width, int height)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->BurnInTexture(texture, left, top, width, height);
    });
}
void projectm_set_deterministic_seed(uint32_t seed)
{
    CApiGuard(__func__, [&] {
        libprojectM::RandomSeed::SetDeterministicSeed(seed);
    });
}
void projectm_clear_deterministic_seed()
{
    CApiGuard(__func__, [&] {
        libprojectM::RandomSeed::ClearDeterministicSeed();
    });
}
bool projectm_is_deterministic_seed_set()
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return libprojectM::RandomSeed::IsDeterministic();
    });
}
void projectm_set_seed(projectm_handle instance, uint32_t seed)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetSeed(seed);
    });
}
void projectm_clear_seed(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetSeed(std::nullopt);
    });
}
static_assert(PROJECTM_RENDER_PATH_BLUR_COPY == libprojectM::EngineContext::BlurCopyPath);
static_assert(PROJECTM_RENDER_PATH_COPY_SHADER == libprojectM::EngineContext::CopyShaderPath);
static_assert(PROJECTM_RENDER_PATH_PER_PIXEL_CPU == libprojectM::EngineContext::PerPixelForceCpu);
void projectm_set_render_path_flags(projectm_handle instance, uint32_t flags)
{
    CApiGuard(__func__, [&] {
        Instance(instance).GetEngineContext().SetRenderPathFlags(
            flags & (PROJECTM_RENDER_PATH_BLUR_COPY | PROJECTM_RENDER_PATH_COPY_SHADER | PROJECTM_RENDER_PATH_PER_PIXEL_CPU));
    });
}
uint32_t projectm_get_render_path_flags(projectm_handle instance)
{
    return CApiGuard(__func__, 0u, [&]() -> uint32_t {
        return Instance(instance).GetEngineContext().RenderPathFlags();
    });
}
void projectm_touch(projectm_handle instance, float x, float y, int pressure, projectm_touch_type touch_type)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->Touch(x, y, pressure, touch_type);
    });
}
void projectm_touch_drag(projectm_handle instance, float x, float y, int pressure)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->TouchDrag(x, y, pressure);
    });
}
void projectm_touch_destroy(projectm_handle instance, float x, float y)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->TouchDestroy(x, y);
    });
}
void projectm_touch_destroy_all(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->TouchDestroyAll();
    });
}
auto projectm_write_debug_image_on_next_frame(projectm_handle, const char*) -> void
{
    CApiGuard(__func__, [&] {
        // UNIMPLEMENTED
    });
}
void projectm_set_log_callback(projectm_log_callback callback, bool current_thread_only, void* user_data)
{
    CApiGuard(__func__, [&] {
        if (current_thread_only)
        {
            libprojectM::Logging::SetThreadCallback({callback, user_data});
        }
        else
        {
            libprojectM::Logging::SetGlobalCallback({callback, user_data});
        }
    });
}
void projectm_set_instance_log_callback(projectm_handle instance, projectm_log_callback callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        Instance(instance).GetEngineContext().SetLogCallback({callback, user_data});
    });
}
void projectm_set_instance_log_level(projectm_handle instance, projectm_log_level log_level)
{
    CApiGuard(__func__, [&] {
        Instance(instance).GetEngineContext().SetLogLevel(static_cast<libprojectM::Logging::LogLevel>(log_level));
    });
}
void projectm_set_log_level(projectm_log_level log_level, bool current_thread_only)
{
    CApiGuard(__func__, [&] {
        if (current_thread_only)
        {
            libprojectM::Logging::SetThreadLogLevel(static_cast<libprojectM::Logging::LogLevel>(log_level));
        }
        else
        {
            libprojectM::Logging::SetGlobalLogLevel(static_cast<libprojectM::Logging::LogLevel>(log_level));
        }
    });
}

