/**
 * @file CApiLiveInput.cpp
 * @brief The C API of projectM-4/live_input.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/live_input.h>

using namespace libprojectM::CApi;

bool projectm_texture_slot_register(projectm_handle instance, const char* name, int width, int height)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (name == nullptr)
        {
            return false;
        }
        return projectMInstance.RegisterLiveTexture(name, width, height);
    });
}
bool projectm_texture_slot_update(projectm_handle instance, const char* name, const void* rgba, size_t bytes)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (name == nullptr || rgba == nullptr)
        {
            return false;
        }
        return projectMInstance.UpdateLiveTexture(name, rgba, bytes);
    });
}
bool projectm_texture_slot_unregister(projectm_handle instance, const char* name)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (name == nullptr)
        {
            return false;
        }
        return projectMInstance.UnregisterLiveTexture(name);
    });
}
bool projectm_eval_set(projectm_handle instance, const char* name, double value)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (name == nullptr)
        {
            return false;
        }
        return projectMInstance.SetHostVariable(name, value);
    });
}
bool projectm_eval_clear(projectm_handle instance, const char* name)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        if (name != nullptr && name[0] == '\0')
        {
            return false;
        }
        // NULL clears every value: ClearHostVariable() takes an empty name for that.
        return projectMInstance.ClearHostVariable(name != nullptr ? name : "");
    });
}
