/**
 * @file CApiPerf.cpp
 * @brief The C API of projectM-4/projectm_perf.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"
#include "EngineContext.hpp"
#include "PerfTimers.hpp"

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif

#include <projectM-4/projectm_perf.h>

using namespace libprojectM::CApi;

void projectm_perf_set_enabled(bool enabled)
{
    CApiGuard(__func__, [&] {
        libprojectM::Perf::SetEnabled(enabled);
    });
}
bool projectm_perf_is_enabled()
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return libprojectM::Perf::IsEnabled();
    });
}
namespace {

void FillFrameTimings(const libprojectM::Perf::FrameTimings& timings, projectm_perf_frame_timings* out_timings)
{
    out_timings->audio_analysis_ms = timings[libprojectM::Perf::Field::AudioAnalysis];
    out_timings->per_frame_eval_ms = timings[libprojectM::Perf::Field::PerFrameEval];
    out_timings->per_pixel_eval_ms = timings[libprojectM::Perf::Field::PerPixelEval];
    out_timings->blur_ms = timings[libprojectM::Perf::Field::Blur];
    out_timings->waveforms_shapes_ms = timings[libprojectM::Perf::Field::WaveformsShapes];
    out_timings->composite_ms = timings[libprojectM::Perf::Field::Composite];
    out_timings->total_ms = timings[libprojectM::Perf::Field::Total];
    out_timings->fps = timings.fps;
    out_timings->shader_link_pending = timings.shaderLinkPending ? 1 : 0;
    out_timings->per_pixel_eval_path = static_cast<int>(timings.perPixelPath);
    out_timings->rhythm_analysis_ms = timings[libprojectM::Perf::Field::RhythmAnalysis];
}

} // namespace
void projectm_perf_get_frame_timings(projectm_perf_frame_timings* out_timings)
{
    CApiGuard(__func__, [&] {
        Required(out_timings, "out_timings");
        FillFrameTimings(libprojectM::Perf::GetLastFrame(), out_timings);
    });
}
void projectm_perf_get_instance_frame_timings(projectm_handle instance, projectm_perf_frame_timings* out_timings)
{
    CApiGuard(__func__, [&] {
        auto& engine = Instance(instance).GetEngineContext();
        Required(out_timings, "out_timings");
        FillFrameTimings(libprojectM::Perf::GetLastFrame(engine.PerfState()), out_timings);
    });
}
// The C and C++ enums are two spellings of one list; this is what keeps them in step.
static_assert(static_cast<int>(libprojectM::Perf::GpuStage::Count) == PROJECTM_PERF_GPU_STAGE_COUNT,
              "projectm_perf_gpu_stage and libprojectM::Perf::GpuStage are out of sync");
static_assert(static_cast<int>(libprojectM::Perf::GpuStage::Present) == PROJECTM_PERF_GPU_STAGE_PRESENT,
              "projectm_perf_gpu_stage and libprojectM::Perf::GpuStage are out of sync");
namespace {

auto WrapGpuStageCallback(projectm_perf_gpu_stage_callback callback, void* userData) -> libprojectM::Perf::GpuStageCallback
{
    if (callback == nullptr)
    {
        return {};
    }
    return [callback, userData](libprojectM::Perf::GpuStage stage) {
        callback(static_cast<projectm_perf_gpu_stage>(stage), userData);
    };
}

} // namespace
void projectm_perf_set_gpu_stage_callback(projectm_perf_gpu_stage_callback callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        libprojectM::Perf::SetGpuStageCallback(libprojectM::Perf::ProcessState(), WrapGpuStageCallback(callback, user_data));
    });
}
void projectm_perf_set_instance_gpu_stage_callback(projectm_handle instance, projectm_perf_gpu_stage_callback callback, void* user_data)
{
    CApiGuard(__func__, [&] {
        auto& engine = Instance(instance).GetEngineContext();
        libprojectM::Perf::SetGpuStageCallback(engine.PerfState(), WrapGpuStageCallback(callback, user_data));
    });
}
projectm_perf_gpu_stage projectm_perf_enter_gpu_stage(int stage)
{
    return CApiGuard(__func__, PROJECTM_PERF_GPU_STAGE_OTHER, [&]() -> projectm_perf_gpu_stage {
        // The parameter is an int on purpose: a projectm_perf_gpu_stage holding a value outside the
        // enum's range is already undefined behavior to load, so it cannot be checked after the fact.
        const int index = stage;
        if (index < 0 || index >= PROJECTM_PERF_GPU_STAGE_COUNT)
        {
            return static_cast<projectm_perf_gpu_stage>(libprojectM::Perf::CurrentGpuStage());
        }
        return static_cast<projectm_perf_gpu_stage>(
            libprojectM::Perf::EnterGpuStage(static_cast<libprojectM::Perf::GpuStage>(index)));
    });
}
void projectm_perf_get_openmp_info(projectm_perf_openmp_info* out_info)
{
    CApiGuard(__func__, [&] {
        Required(out_info, "out_info");
#ifdef PRJM_ENABLE_OPENMP
        out_info->compiled_enabled = true;
        out_info->max_threads = omp_get_max_threads();
#else
        out_info->compiled_enabled = false;
        out_info->max_threads = 1;
#endif
    });
}
int projectm_perf_openmp_thread_count_in_parallel()
{
    return CApiGuard(__func__, 0, [&]() -> int {
#ifdef PRJM_ENABLE_OPENMP
        return omp_get_num_threads();
#else
        return 1;
#endif
    });
}
