/**
 * @file CApiLineRendering.cpp
 * @brief The C API of projectM-4/line_rendering.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/line_rendering.h>

using namespace libprojectM::CApi;

bool projectm_set_line_mode(projectm_handle instance, int32_t mode)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto& projectMInstance = Instance(instance);
        switch (mode)
        {
            case PROJECTM_LINES_SMOOTH:
                projectMInstance.SetLineMode(libprojectM::Renderer::LineMode::Smooth);
                return true;
            case PROJECTM_LINES_CLASSIC:
                projectMInstance.SetLineMode(libprojectM::Renderer::LineMode::Classic);
                return true;
            default:
                return false;
        }
    });
}

int32_t projectm_get_line_mode(projectm_handle instance)
{
    return CApiGuard(__func__, int32_t{PROJECTM_LINES_SMOOTH}, [&]() -> int32_t {
        return Instance(instance).LineMode() == libprojectM::Renderer::LineMode::Classic ? PROJECTM_LINES_CLASSIC : PROJECTM_LINES_SMOOTH;
    });
}

void projectm_set_line_scale(projectm_handle instance, float scale)
{
    CApiGuard(__func__, [&]() {
        Instance(instance).SetLineScale(scale);
    });
}

float projectm_get_line_scale(projectm_handle instance)
{
    return CApiGuard(__func__, 1.0f, [&]() -> float {
        return Instance(instance).LineScale();
    });
}
