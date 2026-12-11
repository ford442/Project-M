/**
 * @file CApiTextureReload.cpp
 * @brief The C API of projectM-4/texture_reload.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/texture_reload.h>

using namespace libprojectM::CApi;

bool projectm_reload_texture(projectm_handle instance, const char* texture_name)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        if (texture_name == nullptr)
        {
            return false;
        }

        auto* projectMInstance = &Instance(instance);

        return projectMInstance->ReloadTexture(texture_name);
    });
}
