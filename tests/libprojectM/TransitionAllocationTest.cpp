/**
 * @file TransitionAllocationTest.cpp
 * @brief A preset transition allocates nothing per frame after its first frame.
 *
 * This translation unit replaces the global operator new/delete with counting versions (the
 * replacement applies to the whole test binary, but only counts while armed). On a real GL
 * context it renders the same two presets with and without a transition running, and requires
 * that the transition adds no allocation to any frame after its first.
 */

#include "HeadlessGlContext.hpp"

#include <gtest/gtest.h>

#include <projectM-4/projectM.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

namespace {

std::atomic<bool> g_counting{false};
std::atomic<size_t> g_allocations{0};

auto CountedAllocate(std::size_t size) -> void*
{
    if (g_counting.load(std::memory_order_relaxed))
    {
        g_allocations.fetch_add(1, std::memory_order_relaxed);
    }
    if (size == 0)
    {
        size = 1;
    }
    if (void* pointer = std::malloc(size))
    {
        return pointer;
    }
    throw std::bad_alloc();
}

/** Counts the operator new calls on this thread's frames while alive. */
class AllocationScope
{
public:
    AllocationScope()
    {
        g_allocations = 0;
        g_counting = true;
    }

    ~AllocationScope()
    {
        g_counting = false;
    }

    AllocationScope(const AllocationScope&) = delete;
    auto operator=(const AllocationScope&) -> AllocationScope& = delete;

    auto Count() const -> size_t
    {
        return g_allocations.load();
    }
};

} // namespace

// The plain forms are replaced; the renderer does not use over-aligned types, so the aligned forms
// stay with the runtime and pair with its aligned deletes. The nothrow forms are replaced only
// under ASan: the deletes below call free(), and ASan's own operator new(size, nothrow) (gtest uses
// it) would hand them a block that is not malloc's, an alloc-dealloc-mismatch. Elsewhere the runtime's
// nothrow forms already pair with the replaced deletes, and under Emscripten replacing them is a
// duplicate-symbol link error (libc++ defines them in the object the plain forms live in).
#if defined(__SANITIZE_ADDRESS__)
#define PROJECTM_TEST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PROJECTM_TEST_ASAN 1
#endif
#endif
auto operator new(std::size_t size) -> void*
{
    return CountedAllocate(size);
}

auto operator new[](std::size_t size) -> void*
{
    return CountedAllocate(size);
}

void operator delete(void* pointer) noexcept
{
    std::free(pointer);
}

void operator delete[](void* pointer) noexcept
{
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t /*size*/) noexcept
{
    std::free(pointer);
}

void operator delete[](void* pointer, std::size_t /*size*/) noexcept
{
    std::free(pointer);
}

#if defined(PROJECTM_TEST_ASAN) && !defined(__EMSCRIPTEN__)
auto operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept -> void*
{
    try
    {
        return CountedAllocate(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

auto operator new[](std::size_t size, const std::nothrow_t& /*tag*/) noexcept -> void*
{
    try
    {
        return CountedAllocate(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

void operator delete(void* pointer, const std::nothrow_t& /*tag*/) noexcept
{
    std::free(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t& /*tag*/) noexcept
{
    std::free(pointer);
}
#endif

namespace {

constexpr double kFps = 60.0;
// No per-frame or per-pixel code and no shaders: what remains per frame is the renderer's own work.
constexpr const char* kPresetA = "[preset00]\nzoom=1.0\ndecay=0.98\nwave_mode=0\n";
constexpr const char* kPresetB = "[preset00]\nzoom=1.01\ndecay=0.97\nwave_mode=1\n";

class TransitionAllocationTest : public testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            return;
        }
        s_context = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!s_context->Valid() || !s_context->InitializeGlad())
        {
            s_context.reset();
        }
    }

    static void TearDownTestSuite()
    {
        s_context.reset();
    }

    void SetUp() override
    {
        if (s_context == nullptr || !s_context->MakeCurrent())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
        m_instance = projectm_create();
        if (m_instance == nullptr)
        {
            GTEST_SKIP() << "projectm_create() is unavailable with this context";
        }
        projectm_set_window_size(m_instance, 64, 64);
        projectm_set_preset_locked(m_instance, true);
        projectm_set_hard_cut_enabled(m_instance, false);
        m_silence.assign(static_cast<size_t>(44100.0 / kFps) * 2, 0.0f);
    }

    void TearDown() override
    {
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
    }

    /** Renders one frame and returns the operator new calls it made. */
    auto RenderFrame() -> size_t
    {
        projectm_pcm_add_float(m_instance, m_silence.data(), static_cast<unsigned int>(m_silence.size() / 2), PROJECTM_STEREO);
        m_time += 1.0 / kFps;
        projectm_set_frame_time(m_instance, m_time);
        AllocationScope scope;
        projectm_opengl_render_frame(m_instance);
        return scope.Count();
    }

    static std::unique_ptr<libprojectM::Test::HeadlessGlContext> s_context;
    projectm_handle m_instance{nullptr};
    std::vector<float> m_silence;
    double m_time{0.0};
};

std::unique_ptr<libprojectM::Test::HeadlessGlContext> TransitionAllocationTest::s_context;

TEST_F(TransitionAllocationTest, TransitionFramesAfterTheFirstAllocateNothing)
{
    // Each preset alone: what rendering it costs without a transition. Both counts include the
    // frame's own work (audio analysis, the sprite list) once.
    projectm_load_preset_data(m_instance, kPresetB, false);
    for (int frame = 0; frame < 10; frame++)
    {
        RenderFrame();
    }
    size_t baselineB = 0;
    for (int frame = 0; frame < 10; frame++)
    {
        baselineB = std::max(baselineB, RenderFrame());
    }

    projectm_load_preset_data(m_instance, kPresetA, false);
    for (int frame = 0; frame < 10; frame++)
    {
        RenderFrame();
    }
    size_t baselineA = 0;
    for (int frame = 0; frame < 10; frame++)
    {
        baselineA = std::max(baselineA, RenderFrame());
    }

    projectm_set_soft_cut_duration(m_instance, 10.0); // Long enough that every frame below is mid-transition.
    projectm_load_preset_data(m_instance, kPresetB, true);
    RenderFrame(); // The transition's first frame resolves its textures.

    // A transition frame renders both presets and blends them. The blend must add nothing: the
    // bound is the two presets' own frames, which counts the frame's own work twice, so it has
    // that much slack (3 allocations today, the transition's noise lookups used to add 17).
    std::vector<size_t> transitionFrames;
    for (int frame = 0; frame < 30; frame++)
    {
        transitionFrames.push_back(RenderFrame());
    }
    for (size_t frame = 0; frame < transitionFrames.size(); frame++)
    {
        EXPECT_LE(transitionFrames[frame], baselineA + baselineB)
            << "transition frame " << frame + 1 << " allocated " << transitionFrames[frame]
            << " times; the two presets alone allocate " << baselineA << " + " << baselineB;
        EXPECT_EQ(transitionFrames[frame], transitionFrames.front())
            << "transition frame allocations vary from frame to frame";
    }
}

} // namespace
