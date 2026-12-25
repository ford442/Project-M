/**
 * @file EvalPathOverride.hpp
 * @brief Forces equations that can run on the GPU onto the CPU, for tests that compare both paths.
 */
#pragma once

#include <cstdlib>

namespace libprojectM {
namespace Test {

/** @brief Sets PROJECTM_PER_PIXEL_EVAL to @p value, or removes it when null (setenv is POSIX-only). */
inline void SetPerPixelEvalOverride(const char* value)
{
#ifdef _WIN32
    _putenv_s("PROJECTM_PER_PIXEL_EVAL", value != nullptr ? value : "");
#else
    if (value != nullptr)
    {
        setenv("PROJECTM_PER_PIXEL_EVAL", value, 1);
    }
    else
    {
        unsetenv("PROJECTM_PER_PIXEL_EVAL");
    }
#endif
}

} // namespace Test
} // namespace libprojectM
