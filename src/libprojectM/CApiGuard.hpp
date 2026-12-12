/**
 * @file CApiGuard.hpp
 * @brief What every C API translation unit shares: the exception barrier and argument checks.
 *
 * The C API (the projectM-4/ headers in src/api/include) is implemented in one translation unit per public
 * header: ProjectMCWrapper.cpp (core, memory, callbacks, render_opengl, debug, logging, touch)
 * and CApi<Header>.cpp for the rest. Each export runs its body in CApiGuard(), so no exception
 * crosses the C ABI.
 */
#pragma once

#include "ProjectMCWrapper.hpp"

#include <Logging.hpp>

#include <exception>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace libprojectM {
namespace CApi {

/**
 * @brief Runs one C API export's body so that no exception crosses the C ABI.
 *
 * A std::exception or anything else thrown by @a body is logged with the export's name, and
 * @a fallback is returned instead. Invalid arguments (a null handle, a null pointer the export
 * needs) are thrown by Instance() and Required() inside the body, so they take the same path.
 */
template<typename Body>
auto CApiGuard(const char* function, std::invoke_result_t<Body&> fallback, Body&& body) noexcept -> std::invoke_result_t<Body&>
{
    using libprojectM::Logging;

    try
    {
        return body();
    }
    catch (const std::exception& e)
    {
        try
        {
            LOG_ERROR(std::string(function) + ": " + e.what());
        }
        catch (...)
        {
        }
    }
    catch (...)
    {
        try
        {
            LOG_ERROR(std::string(function) + ": unknown exception");
        }
        catch (...)
        {
        }
    }
    return fallback;
}

template<typename Body>
void CApiGuard(const char* function, Body&& body) noexcept
{
    CApiGuard(function, false, [&body] {
        body();
        return true;
    });
}

inline auto Instance(projectm_handle instance) -> libprojectM::projectMWrapper&
{
    if (instance == nullptr)
    {
        throw std::invalid_argument("null projectm_handle");
    }
    return *reinterpret_cast<libprojectM::projectMWrapper*>(instance);
}

template<typename T>
auto Required(T* pointer, const char* argument) -> T*
{
    if (pointer == nullptr)
    {
        throw std::invalid_argument(std::string("null ") + argument);
    }
    return pointer;
}

} // namespace CApi
} // namespace libprojectM
