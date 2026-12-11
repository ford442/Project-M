/**
 * @file CApiPresetPrepare.cpp
 * @brief The C API of projectM-4/preset_prepare.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"
#include "PresetPrepareJob.hpp"

#include <projectM-4/preset_prepare.h>

using namespace libprojectM::CApi;

struct projectm_preset_prepare_job {
    std::unique_ptr<libprojectM::PresetPrepareJob> job;
};
projectm_preset_prepare_job_handle projectm_preset_prepare_begin_file(projectm_handle instance, const char* filename)
{
    return CApiGuard(__func__, nullptr, [&]() -> projectm_preset_prepare_job_handle {
        auto* projectMInstance = &Instance(instance);
        return new projectm_preset_prepare_job{projectMInstance->BeginPreparePresetFile(Required(filename, "filename"))};
    });
}
projectm_preset_prepare_job_handle projectm_preset_prepare_begin_file_contents(projectm_handle instance, const char* filename,
                                                                               const char* data, size_t length)
{
    return CApiGuard(__func__, nullptr, [&]() -> projectm_preset_prepare_job_handle {
        auto* projectMInstance = &Instance(instance);
        std::string contents = length > 0 ? std::string(Required(data, "data"), length) : std::string();
        return new projectm_preset_prepare_job{projectMInstance->BeginPreparePresetFile(Required(filename, "filename"), std::move(contents))};
    });
}
projectm_preset_prepare_job_handle projectm_preset_prepare_begin_data(projectm_handle instance, const char* data)
{
    return CApiGuard(__func__, nullptr, [&]() -> projectm_preset_prepare_job_handle {
        auto* projectMInstance = &Instance(instance);
        return new projectm_preset_prepare_job{projectMInstance->BeginPreparePresetData(Required(data, "data"))};
    });
}
void projectm_preset_prepare_run(projectm_preset_prepare_job_handle job)
{
    CApiGuard(__func__, [&] {
        if (job != nullptr && job->job)
        {
            job->job->Run();
        }
    });
}
bool projectm_preset_prepare_failed(projectm_preset_prepare_job_handle job)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return job != nullptr && job->job && job->job->HasRun() && job->job->Failed();
    });
}
void projectm_load_prepared_preset(projectm_handle instance, projectm_preset_prepare_job_handle job,
                                   bool smooth_transition)
{
    CApiGuard(__func__, [&] {
        if (job == nullptr)
        {
            return;
        }
        std::unique_ptr<projectm_preset_prepare_job> owned(job);
        auto* projectMInstance = &Instance(instance);
        projectMInstance->LoadPreparedPreset(std::move(owned->job), smooth_transition);
    });
}
bool projectm_poll_pending_preset(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->PollPendingPreset();
    });
}
void projectm_set_parallel_shader_compile(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetParallelShaderCompile(enabled);
    });
}
bool projectm_get_parallel_shader_compile(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->ParallelShaderCompile();
    });
}
void projectm_preset_prepare_free(projectm_preset_prepare_job_handle job)
{
    CApiGuard(__func__, [&] {
        delete job;
    });
}
