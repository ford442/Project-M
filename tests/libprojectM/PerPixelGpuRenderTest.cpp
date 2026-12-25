/**
 * @file PerPixelGpuRenderTest.cpp
 * @brief End-to-end check that the GPU per-pixel path renders what the CPU path renders.
 *
 * PerPixelGlslLoweringTest proves the generated GLSL computes the same ten transform
 * channels as the evaluator. This file closes the remaining gap: that those channels
 * are wired into the warp vertex shader correctly, that the per-frame seeds and
 * uniforms arrive, and that the resulting frame looks the same.
 *
 * Each preset is rendered twice through the full engine at a fixed seed and a fixed
 * frame clock -- once with PROJECTM_PER_PIXEL_EVAL=cpu, once on the default path --
 * and the two framebuffers are compared. The warp mesh feeds back into itself every
 * frame, so this also catches a difference too small to see in one frame but that
 * compounds over a sequence.
 *
 * The named list is the top of docs/PRESET_WORKLIST.md: the presets whose dominant
 * cost is per-pixel equations, which are the ones the GPU path exists for.
 */

#include "HeadlessGlContext.hpp"

#include <MilkdropPreset/PerPixelContext.hpp>
#include <MilkdropPreset/PerPixelGlslLowering.hpp>
#include <MilkdropPreset/PresetFileParser.hpp>

#include "TestGl.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <projectM-4/projectM.h>

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif

using libprojectM::MilkdropPreset::PerPixelContext;
using libprojectM::MilkdropPreset::PerPixelGlslLowering;
using libprojectM::MilkdropPreset::PresetFileParser;

namespace {

constexpr int kWidth = 192;
constexpr int kHeight = 144;
constexpr double kFrameStep = 1.0 / 60.0;

/**
 * @brief Frame counts for the two comparisons.
 *
 * The warp mesh samples the previous frame, so a preset is a feedback system and most
 * of them are chaotic: any difference in the last bits of a UV -- between the double
 * CPU evaluator and the 32-bit shader, but equally between two GPUs -- is amplified
 * frame over frame.
 *
 * (Phase 1 measured that growth on `390 threx no more warningsce amy-able.milk` -- mean
 * channel difference 0 at frame 1, 0.0004 at frame 2, 0.46 at frame 5 -- and put it down
 * to rounding. Two CPU-path renders of that preset diverge the same way, 0.0002 at frame 2
 * and 0.29 at frame 4, so it was never a per-pixel measurement; see ReproducesItself().)
 *
 * So the assertion lives at the short horizon, where a real fault (a channel not
 * wired through, a uniform not uploaded, a seed missed) shows up immediately and
 * hugely, while rounding has not yet had time to compound. The long horizon is
 * rendered and reported, because its trend is worth seeing, but it is not a pass/fail
 * criterion for a chaotic system.
 */
constexpr int kShortFrames = 8;
constexpr int kLongFrames = 40;

/**
 * @brief Two bars, for two different things.
 *
 * The inputs both paths see are bit-identical: x, y, rad and ang are all computed in
 * 32-bit float on the CPU too, and the GPU derives them from the same vertex
 * attributes with the same operations in the same order. Only the evaluation itself
 * differs, double against float, so anything past the fault bar means a value never
 * arrived rather than a value rounded differently.
 *
 * Below the fault bar there can still be a preset that diverges visibly: per-pixel code
 * whose output is a step function of a continuous input -- `seg = int(seg)`,
 * `equal(seg, num)`, `above(seg, 0)` -- flips a whole segment when rounding pushes the
 * input across the step, and the boundary sweeps across the mesh as `time` advances.
 * None of the heavy presets that reproduce themselves does so today; the budget allows
 * one rather than pretending the class cannot exist, and a change that adds more shows
 * up here.
 */
constexpr double kFaultDifferingShare = 0.02;
constexpr double kFaultMeanAbsolute = 4.0;
constexpr double kCloseDifferingShare = 0.005;
constexpr double kCloseMeanAbsolute = 1.0;
constexpr std::size_t kVisiblyDifferentBudget = 1;

/**
 * @brief The heaviest presets in docs/PRESET_WORKLIST.md whose dominant term is
 *        per-pixel equations, plus the trivial per-pixel fixture from the golden set.
 */
const char* const kFixturePreset = "/110-per_pixel.milk";

const char* const kHeavyPresets[] = {
    "sun fan phoets newborns of satan.milk",
    "sun fan phoets.milk",
    "Mashup ADAMFX 2 Flexi + Geiss - Bipolar vs. reaction diffusion + Another Flexi + Fishbrain  + Digitaly imported + Fernie Ernie 3.milk",
    "bdrv et.AL Aderrasi - Accelerator (orbital Migraine)bdrv94 gdy neck problem solution (tense for hours) atrocious (adj.) fellucinate (n.).milk",
    "jambi abrachordabra jumaenzhi simzaelavimn - 1-ret.milk",
    "jambi abrachordabra jumaenzhi simzaelavimn - best boy dolly grip affair.milk",
    "amock fuck.milk",
    "bdrv flexi - shuriken 2 nz+ treat your conic section whores right.milk",
    "big hock sara silverman.milk",
    "youtube - broadcast yourself - smudge drug weinredong daemboniq gesturth.milk",
    "Weizenbaum, Hofstadter, Metzinger et al - brain-drain.milk",
    "390 threx no more warningsce amy-able.milk",
    "27_super_goats - mandelbrot - flx grid reference - pussies and booties (schwrequetomb).milk",
    "suksma - mandolinkrotch zet.milk",
    "suksma - kooperpear donglong.milk",
    "shifter - robotopia v2 molding chaos - little miss scale oven vs scala nz+.milk",
    "shifter - robotopia v2 nz+.milk",
    "shifter - robotopia v2 nz amplitudinal god modulation.milk",
    "fleekus flokus - fucking violent and insane homicidal air molecules - 778.milk",
    "shifter - robotopia v2 molding chaos all four waves.milk",
    "suksma - shifter - spincycle c - skin sheen specular highlights on dry warm tan ass.milk",
    "shifter - robotopia v2 molding chaos - little miss scale oven vs scala.milk",
    "shifter - robotopia v2 molding chaos.milk",
    "shifter - robotopia v2 roam3.milk",
    "shifter - robotopia v2.milk",
    "shifter - bronchiole conjoin (beta 4) - fight it.milk",
    "bdrv + al Rovastar - Fractopia bdrv132456 mix bleuarg - bloomberg quadogy.milk",
    "Flexi + geiss - botnet nz+ of the friar.milk",
    "Hexcollie, BDRV n Flexi - Cosmic evolution.milk",
    "in the end life is the infinite border between chaos and order.milk",
};

/** @brief How two renderings of the same preset differ. */
struct FrameDifference
{
    double meanAbsolute{};   //!< Mean per-channel difference, 0..255.
    double maxAbsolute{};    //!< Largest per-channel difference, 0..255.
    double differingShare{}; //!< Share of channels differing by more than 8/255.
};

/** @brief Sets PROJECTM_PER_PIXEL_EVAL to @p value, or removes it when null (setenv is POSIX-only). */
void SetPerPixelEvalOverride(const char* value)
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

/** @brief Called before each frame is rendered, e.g. to resize the instance mid-run. */
using FrameHook = std::function<void(projectm_handle instance, int frame)>;

/** @brief Renders one preset into an offscreen framebuffer and returns its pixels. */
auto RenderPreset(const std::string& path, bool forceCpuPerPixel, int frames, std::string& error,
                  const FrameHook& beforeFrame = {})
    -> std::vector<unsigned char>
{
    // Read at preset-compile time by MilkdropPreset::LowerPerPixelCodeToGlsl(), so it
    // has to be in place before the preset is loaded.
    if (forceCpuPerPixel)
    {
        SetPerPixelEvalOverride("cpu");
    }
    else
    {
        SetPerPixelEvalOverride(nullptr);
    }

    // A fixed seed pins the noise textures and every other random draw, so the only
    // thing left that could differ between the two runs is the per-pixel path itself.
    projectm_set_deterministic_seed(0x5eed1234u);

#ifdef PRJM_ENABLE_OPENMP
    // With OpenMP the CPU path gives every thread its own evaluation context, so state a
    // preset carries from vertex to vertex is carried per thread, and the picture depends
    // on the thread count. The GPU path's CPU slice reproduces single-threaded evaluation,
    // which is the only exact reference, so the CPU side is rendered on one thread. (Set
    // before projectm_create(): the preset sizes its per-thread context pool at load.)
    const int threads = omp_get_max_threads();
    if (forceCpuPerPixel)
    {
        omp_set_num_threads(1);
    }
#endif

    GLuint texture = 0;
    GLuint framebuffer = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);

    std::vector<unsigned char> pixels;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        error = "offscreen framebuffer incomplete";
    }
    else
    {
        auto* instance = projectm_create();
        if (instance == nullptr)
        {
            error = "projectm_create() failed";
        }
        else
        {
            projectm_set_window_size(instance, kWidth, kHeight);
            projectm_set_preset_duration(instance, 3600.0);
            projectm_set_soft_cut_duration(instance, 0.0);
            projectm_load_preset_file(instance, path.c_str(), false);

            for (int frame = 0; frame < frames; frame++)
            {
                if (beforeFrame)
                {
                    beforeFrame(instance, frame);
                }
                projectm_set_frame_time(instance, static_cast<double>(frame) * kFrameStep);
                projectm_opengl_render_frame_fbo(instance, framebuffer);
            }

            pixels.resize(static_cast<std::size_t>(kWidth) * kHeight * 4);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glReadPixels(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

            projectm_destroy(instance);
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &texture);
    projectm_clear_deterministic_seed();
    SetPerPixelEvalOverride(nullptr);
#ifdef PRJM_ENABLE_OPENMP
    omp_set_num_threads(threads);
#endif

    return pixels;
}

auto Compare(const std::vector<unsigned char>& first, const std::vector<unsigned char>& second)
    -> FrameDifference
{
    FrameDifference difference;
    if (first.size() != second.size() || first.empty())
    {
        difference.meanAbsolute = 255.0;
        difference.maxAbsolute = 255.0;
        difference.differingShare = 1.0;
        return difference;
    }

    double total = 0.0;
    std::size_t differing = 0;
    std::size_t counted = 0;
    for (std::size_t index = 0; index < first.size(); index++)
    {
        if (index % 4 == 3)
        {
            continue; // alpha carries no picture
        }
        const double delta = std::abs(static_cast<double>(first[index]) -
                                      static_cast<double>(second[index]));
        total += delta;
        difference.maxAbsolute = std::max(difference.maxAbsolute, delta);
        if (delta > 8.0)
        {
            differing++;
        }
        counted++;
    }

    difference.meanAbsolute = total / static_cast<double>(counted);
    difference.differingShare = static_cast<double>(differing) / static_cast<double>(counted);
    return difference;
}

/** @brief True if this preset's per-pixel code is one the compiler accepts. */
auto Lowers(const std::string& path, std::string& reason, bool& cpuSlice) -> bool
{
    cpuSlice = false;
    PresetFileParser parser;
    if (!parser.Read(path))
    {
        reason = "preset could not be parsed";
        return false;
    }
    const auto code = parser.GetCode("per_pixel_");
    if (code.empty())
    {
        reason = "preset has no per-pixel code";
        return false;
    }

    PerPixelContext context(nullptr, nullptr);
    context.RegisterBuiltinVariables();
    try
    {
        context.CompilePerPixelCode(code);
    }
    catch (const std::exception& exception)
    {
        reason = exception.what();
        return false;
    }

    const auto lowering = PerPixelGlslLowering::Lower(context.perPixelCodeHandle);
    reason = lowering.reason;
    cpuSlice = lowering.cpuSlice != nullptr;
    return lowering.lowered;
}

class PerPixelGpuRenderTest : public testing::Test
{
protected:
    /**
     * @brief One GL context for the whole suite.
     *
     * projectM's GL resolver fixes its backend (EGL or GLX) at the first projectm_create()
     * in the process and, with its strict context gate, refuses later instances unless a
     * context of that kind is current. A fresh SDL context per test does not reliably come
     * up as the same kind, which made the second test here fail projectm_create() in about
     * half the runs, before and independently of anything this suite checks.
     */
    static void SetUpTestSuite()
    {
        if (!PerPixelGlslLowering::Available() || !libprojectM::Test::HeadlessGlContext::IsAvailable())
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
        if (!PerPixelGlslLowering::Available())
        {
            GTEST_SKIP() << "built without access to the projectM-Eval expression tree";
        }
        if (s_context == nullptr || !s_context->MakeCurrent())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
    }

    /**
     * @brief True if two CPU-path renders of @p path agree exactly.
     *
     * rand() in per-frame, wave or shape code draws from projectM-Eval's Mersenne Twister,
     * which is process-wide and cannot be reseeded or rewound. A preset that draws from it
     * every frame therefore renders differently each time it is loaded in the same process,
     * whichever per-pixel path it takes, and comparing its two paths would measure the
     * random numbers rather than the compiler. (Per-pixel rand() on the GPU path is checked
     * exactly, against a resettable stand-in, in PerPixelGlslLoweringTest.)
     */
    auto ReproducesItself(const std::string& path, int frames) -> bool
    {
        std::string error;
        const auto first = RenderPreset(path, true, frames, error);
        if (first.empty())
        {
            ADD_FAILURE() << "CPU render of " << path << " failed: " << error;
            return false;
        }
        const auto second = RenderPreset(path, true, frames, error);
        return Compare(first, second).maxAbsolute == 0.0;
    }

    /**
     * @brief Renders @p path both ways and returns how the two frames differ.
     *
     * The tolerance is perceptual, not exact: the CPU evaluates in double and the
     * shader in 32-bit float, and the warp mesh feeds its own output back in every
     * frame, so the two sequences drift slightly. What must not happen is a different
     * picture, which shows up as a large share of visibly different pixels.
     */
    auto CompareBothPaths(const std::string& path, int frames, FrameDifference& difference) -> bool
    {
        std::string error;
        const auto cpuPixels = RenderPreset(path, true, frames, error);
        if (cpuPixels.empty())
        {
            ADD_FAILURE() << "CPU render of " << path << " failed: " << error;
            return false;
        }
        const auto gpuPixels = RenderPreset(path, false, frames, error);
        if (gpuPixels.empty())
        {
            ADD_FAILURE() << "GPU render of " << path << " failed: " << error;
            return false;
        }

        difference = Compare(cpuPixels, gpuPixels);
        return true;
    }

    static std::unique_ptr<libprojectM::Test::HeadlessGlContext> s_context;
};

std::unique_ptr<libprojectM::Test::HeadlessGlContext> PerPixelGpuRenderTest::s_context;

} // namespace

/**
 * @brief The trivial per-pixel fixture from the golden set must be pixel-identical.
 *
 * `zoom = 0.9615 - rad*0.1` has no accumulation and no stiff function, so there is no
 * excuse for the two paths to differ here at all.
 */
TEST_F(PerPixelGpuRenderTest, TrivialPerPixelFixtureRendersIdentically)
{
    const std::string path = std::string(PROJECTM_PRESET_TESTS_DIR) + kFixturePreset;
    if (!std::filesystem::exists(path))
    {
        GTEST_SKIP() << "fixture preset not present: " << path;
    }

    std::string reason;
    bool cpuSlice = false;
    ASSERT_TRUE(Lowers(path, reason, cpuSlice)) << "fixture no longer lowers: " << reason;

    FrameDifference difference;
    ASSERT_TRUE(CompareBothPaths(path, kLongFrames, difference));

    std::cout << "[  RENDER  ] " << kFixturePreset << " (" << kLongFrames
              << " frames): mean " << difference.meanAbsolute << ", max "
              << difference.maxAbsolute << ", differing "
              << difference.differingShare * 100.0 << "%\n";

    // No accumulation and no stiff function here, so even the long sequence must match
    // exactly. If this one drifts, something is genuinely wired wrong.
    EXPECT_LE(difference.maxAbsolute, 1.0)
        << "the fixture preset should render identically on both paths";
}

#ifdef PRJM_ENABLE_OPENMP
/**
 * @brief Raising the OpenMP thread count after a preset loaded never shares an eval context.
 *
 * The preset sizes its per-thread context pool from omp_get_max_threads() at load, and the
 * CPU side of RenderPreset() loads on one thread, so the pool is empty. Raising the count
 * afterwards used to run several threads on the one non-re-entrant perPixelContext, a data
 * race that scrambles x/y/rad/ang between vertices. The parallel-for is now capped at the
 * pool size, so the render must match a plain single-threaded one exactly.
 */
TEST_F(PerPixelGpuRenderTest, ThreadCountRaisedAfterLoadStaysOnOwnContexts)
{
    const std::string path = std::string(PROJECTM_PRESET_TESTS_DIR) + kFixturePreset;
    if (!std::filesystem::exists(path))
    {
        GTEST_SKIP() << "fixture preset not present: " << path;
    }

    const int threads = omp_get_max_threads();
    const FrameHook raiseThreads = [threads](projectm_handle /*instance*/, int frame) {
        if (frame == 0)
        {
            omp_set_num_threads(std::max(4, threads * 2));
        }
    };

    std::string error;
    const auto reference = RenderPreset(path, true, kShortFrames, error);
    ASSERT_TRUE(error.empty()) << error;
    const auto raised = RenderPreset(path, true, kShortFrames, error, raiseThreads);
    ASSERT_TRUE(error.empty()) << error;

    const auto difference = Compare(reference, raised);
    EXPECT_EQ(difference.maxAbsolute, 0.0)
        << "threads beyond the context pool evaluated on a shared context";
}
#endif

/**
 * @brief The static warp grid is re-uploaded when the viewport or the mesh size changes.
 *
 * Positions, radius/angle and indices are uploaded once, not every frame, so a resize
 * must mark them dirty. The fixture preset renders identically on both paths, and the
 * two paths use the uploaded radius/angle differently (the GPU path derives rad and ang
 * from the attribute, the CPU path evaluates from its own copy and only draws with it), so
 * a stale upload after the change shows up as a difference. The square viewport changes
 * the aspect ratio, and with it every radius and angle.
 */
TEST_F(PerPixelGpuRenderTest, ResizeAndMeshChangeReuploadTheStaticGrid)
{
    const std::string path = std::string(PROJECTM_PRESET_TESTS_DIR) + kFixturePreset;
    if (!std::filesystem::exists(path))
    {
        GTEST_SKIP() << "fixture preset not present: " << path;
    }

    const FrameHook resize = [](projectm_handle instance, int frame) {
        if (frame == 4)
        {
            projectm_set_window_size(instance, kHeight, kHeight);
        }
        if (frame == 8)
        {
            projectm_set_mesh_size(instance, 32, 24);
        }
    };

    std::string error;
    const auto cpuPixels = RenderPreset(path, true, 12, error, resize);
    ASSERT_FALSE(cpuPixels.empty()) << error;
    const auto gpuPixels = RenderPreset(path, false, 12, error, resize);
    ASSERT_FALSE(gpuPixels.empty()) << error;

    const auto difference = Compare(cpuPixels, gpuPixels);
    std::cout << "[  RENDER  ] resize + mesh change (12 frames): mean " << difference.meanAbsolute
              << ", max " << difference.maxAbsolute << "\n";
    EXPECT_LE(difference.maxAbsolute, 1.0);
}

/**
 * @brief A preset with carried per-pixel state renders the same on both paths.
 *
 * `acc` carries over from vertex to vertex and frame to frame, so the GPU path runs that
 * statement on the CPU (PerPixelMesh::RunCpuSlice()) and hands the value to the shader in
 * a vertex attribute. It drives dx and dy strongly, so a value that arrives in the wrong
 * attribute, component or vertex redraws the picture. The border gives the warp something
 * to move: with silent audio most real presets render black here, which compares equal
 * whether or not anything is wired up.
 */
TEST_F(PerPixelGpuRenderTest, CarriedStateRendersTheSameOnBothPaths)
{
    // Twice: with the default warp shader (PerPixelMesh composes the vertex shader) and with
    // a preset warp shader (MilkdropShader composes it, and binds its own program).
    for (const bool customWarpShader : {false, true})
    {
        SCOPED_TRACE(customWarpShader ? "custom warp shader" : "default warp shader");

        const auto path = (std::filesystem::temp_directory_path() / "projectm-carried-per-pixel-test.milk").string();
        {
            std::ofstream preset(path);
            preset << "[preset00]\n";
            if (customWarpShader)
            {
                preset << "MILKDROP_PRESET_VERSION=201\n"
                          "PSVERSION=2\n"
                          "PSVERSION_WARP=2\n"
                          "PSVERSION_COMP=0\n";
            }
            preset << "fDecay=0.97\n"
                      "fWaveAlpha=0\n"
                      "zoom=1.0\n"
                      "warp=0\n"
                      "ob_size=0.06\n"
                      "ob_r=1\n"
                      "ob_g=0.6\n"
                      "ob_b=0.2\n"
                      "ob_a=1\n"
                      "ib_size=0.02\n"
                      "ib_r=0.2\n"
                      "ib_g=0.4\n"
                      "ib_b=1\n"
                      "ib_a=1\n"
                      "per_pixel_1=acc = acc + 0.0137;\n"
                      "per_pixel_2=wobble = sin(x*11 + time*1.7)*cos(y*7 - time*0.9) + sin(rad*13 + ang*3);\n"
                      "per_pixel_3=swirl = atan2(y - 0.5, x - 0.5)*0.3 + pow(abs(wobble) + 0.2, 1.4)*0.1;\n"
                      "per_pixel_4=dx = dx + 0.012*sin(acc*7 + y*3) + 0.004*wobble;\n"
                      "per_pixel_5=dy = dy + 0.012*cos(acc*5 - x*4) - 0.004*swirl;\n"
                      "per_pixel_6=zoom = zoom + 0.02*sin(rad*9 + time) + 0.01*swirl;\n"
                      "per_pixel_7=rot = rot + 0.01*wobble*sin(time*0.5);\n";
            if (customWarpShader)
            {
                preset << "warp_1=`shader_body\n"
                          "warp_2=`{\n"
                          "warp_3=`    ret = tex2D(sampler_main, uv).xyz * 0.98;\n"
                          "warp_4=`}\n";
            }
        }

        PerPixelContext context(nullptr, nullptr);
        context.RegisterBuiltinVariables();
        PresetFileParser parser;
        ASSERT_TRUE(parser.Read(path));
        context.CompilePerPixelCode(parser.GetCode("per_pixel_"));
        const auto lowering = PerPixelGlslLowering::Lower(context.perPixelCodeHandle);
        ASSERT_TRUE(lowering.lowered) << lowering.reason;
        ASSERT_NE(lowering.cpuSlice, nullptr) << "the fixture no longer exercises the CPU slice";

        std::string error;
        const auto cpuPixels = RenderPreset(path, true, kShortFrames, error);
        ASSERT_FALSE(cpuPixels.empty()) << error;
        const auto lit = std::count_if(cpuPixels.begin(), cpuPixels.end(), [](unsigned char value) { return value > 16; });
        ASSERT_GT(lit, static_cast<long>(cpuPixels.size() / 20)) << "the fixture renders (nearly) black; nothing is compared";

        FrameDifference shortRun;
        ASSERT_TRUE(CompareBothPaths(path, kShortFrames, shortRun));
        FrameDifference longRun;
        ASSERT_TRUE(CompareBothPaths(path, kLongFrames, longRun));
        std::filesystem::remove(path);

        std::cout << "[  RENDER  ] carried-state fixture, " << (customWarpShader ? "custom" : "default")
                  << " warp shader: " << kShortFrames << " frames mean " << shortRun.meanAbsolute
                  << " differing " << shortRun.differingShare * 100.0 << "%, " << kLongFrames
                  << " frames mean " << longRun.meanAbsolute << " differing "
                  << longRun.differingShare * 100.0 << "%\n";

        EXPECT_LE(shortRun.differingShare, kCloseDifferingShare);
        EXPECT_LE(shortRun.meanAbsolute, kCloseMeanAbsolute);
    }
}

/**
 * @brief The heavy presets that lower must render the same picture on both paths.
 *
 * This is acceptance criterion 1 of #227, minus the frame-time half, which needs a GPU
 * this environment does not have: at least five currently-heavy presets run on the GPU
 * per-pixel path at equal screenshot similarity.
 */
TEST_F(PerPixelGpuRenderTest, HeavyPresetsRenderTheSameOnBothPaths)
{
    int checked = 0;
    int withCpuSlice = 0;
    int refused = 0;
    int notReproducible = 0;
    std::vector<std::string> visiblyDifferent;

    for (const auto* name : kHeavyPresets)
    {
        const std::string path = std::string(PROJECTM_WEEKS_PRESETS_DIR) + "/" + name;
        if (!std::filesystem::exists(path))
        {
            continue;
        }

        std::string reason;
        bool cpuSlice = false;
        if (!Lowers(path, reason, cpuSlice))
        {
            refused++;
            std::cout << "[  RENDER  ] " << name << ": stays on CPU (" << reason << ")\n";
            continue;
        }

        if (!ReproducesItself(path, kShortFrames))
        {
            notReproducible++;
            std::cout << "[  RENDER  ] " << name << ": not compared, two CPU renders already differ "
                      << "(rand() outside the per-pixel code)\n";
            continue;
        }

        FrameDifference shortRun;
        if (!CompareBothPaths(path, kShortFrames, shortRun))
        {
            continue;
        }
        FrameDifference longRun;
        if (!CompareBothPaths(path, kLongFrames, longRun))
        {
            continue;
        }
        checked++;
        if (cpuSlice)
        {
            withCpuSlice++;
        }

        std::cout << "[  RENDER  ] " << name << (cpuSlice ? " [cpu slice]" : "") << ": " << kShortFrames << " frames mean "
                  << shortRun.meanAbsolute << " differing " << shortRun.differingShare * 100.0
                  << "%, " << kLongFrames << " frames mean " << longRun.meanAbsolute
                  << " differing " << longRun.differingShare * 100.0 << "%\n";

        // The hard bar catches a fault: a channel not wired through, a uniform never
        // uploaded, a seed missed. Any of those redraws the picture, which lands in the
        // tens for the mean and in the tens of percent for the differing share.
        EXPECT_LE(shortRun.differingShare, kFaultDifferingShare)
            << name << ": " << shortRun.differingShare * 100.0
            << "% of channels differ by more than 8/255 after " << kShortFrames << " frames";
        EXPECT_LE(shortRun.meanAbsolute, kFaultMeanAbsolute)
            << name << ": mean channel difference " << shortRun.meanAbsolute << " after "
            << kShortFrames << " frames";

        if (shortRun.differingShare > kCloseDifferingShare ||
            shortRun.meanAbsolute > kCloseMeanAbsolute)
        {
            visiblyDifferent.push_back(name);
        }
    }

    std::cout << "[  RENDER  ] " << checked << " heavy presets rendered on the GPU path ("
              << withCpuSlice << " with a CPU slice), " << refused << " stayed on the CPU, "
              << notReproducible << " not reproducible within one process\n";
    for (const auto& name : visiblyDifferent)
    {
        std::cout << "[  RENDER  ]   visibly different at " << kShortFrames << " frames: "
                  << name << "\n";
    }

    EXPECT_GE(checked, 5) << "fewer than five heavy presets reach the GPU per-pixel path";
    EXPECT_GE(withCpuSlice, 3) << "fewer than three heavy presets exercise the CPU slice end to end";
    EXPECT_LE(visiblyDifferent.size(), kVisiblyDifferentBudget)
        << visiblyDifferent.size() << " of " << checked
        << " presets differ visibly between the two paths; the budget is "
        << kVisiblyDifferentBudget;
}

/**
 * @brief The pm_* musical-time variables reach per-frame, per-pixel (both paths) and shader
 *        code, and change nothing for a preset that does not read them.
 *
 * No audio is fed, so pm_rhythm_conf is 0; a tempo hint makes it 1. Each fixture reads it in
 * one place only, so the two renders differ only if that place sees the variable.
 */
TEST_F(PerPixelGpuRenderTest, RhythmVariablesReachEveryCodePath)
{
    const FrameHook hint = [](projectm_handle instance, int frame) {
        if (frame == 0)
        {
            projectm_set_rhythm_hint(instance, 120.0f);
        }
    };

    struct Fixture
    {
        const char* name;
        const char* body;
        bool forceCpu;
    };
    const Fixture fixtures[] = {
        {"per-frame", "per_frame_1=ob_a = pm_rhythm_conf; ob_size = 0.2*pm_rhythm_conf;\n", false},
        {"per-pixel on the GPU", "per_pixel_1=zoom = 1 - 0.3*pm_rhythm_conf*rad;\n", false},
        {"per-pixel on the CPU", "per_pixel_1=zoom = 1 - 0.3*pm_rhythm_conf*rad;\n", true},
        {"custom shape",
         "shapecode_0_enabled=1\nshapecode_0_sides=4\nshapecode_0_rad=0.3\nshapecode_0_r=1\nshapecode_0_g=1\n"
         "shapecode_0_b=1\nshapecode_0_a=0\nshapecode_0_r2=1\nshapecode_0_g2=1\nshapecode_0_b2=1\nshapecode_0_a2=0\n"
         "shape_0_per_frame1=a = pm_rhythm_conf; a2 = pm_rhythm_conf;\n",
         false},
        {"custom waveform",
         "wavecode_0_enabled=1\nwavecode_0_samples=128\nwavecode_0_bDrawThick=1\nwavecode_0_r=1\nwavecode_0_g=1\n"
         "wavecode_0_b=1\nwavecode_0_a=1\n"
         "wave_0_per_point1=x = sample; y = 0.5; a = pm_rhythm_conf;\n",
         false},
        {"composite shader",
         "MILKDROP_PRESET_VERSION=201\nPSVERSION=2\nPSVERSION_WARP=0\nPSVERSION_COMP=2\n"
         "comp_1=`shader_body\ncomp_2=`{\n"
         "comp_3=`    ret = tex2D(sampler_main, uv).xyz + float3(pm_rhythm_conf, pm_bpm / 240.0, 0);\n"
         "comp_4=`}\n",
         false},
    };

    const auto path = (std::filesystem::temp_directory_path() / "projectm-rhythm-variables-test.milk").string();
    for (const auto& fixture : fixtures)
    {
        SCOPED_TRACE(fixture.name);
        {
            std::ofstream preset(path);
            preset << "[preset00]\n"
                      "fDecay=0.9\n"
                      "fWaveAlpha=0\n"
                      "zoom=1.0\n"
                      "warp=0\n"
                      "ob_size=0.0\n"
                      "ob_r=1\n"
                      "ob_g=0.5\n"
                      "ob_b=0.2\n"
                      "ob_a=0\n"
                      "ib_size=0.05\n"
                      "ib_r=0.2\n"
                      "ib_g=0.4\n"
                      "ib_b=1\n"
                      "ib_a=1\n"
                   << fixture.body;
        }

        std::string error;
        const auto withoutHint = RenderPreset(path, fixture.forceCpu, kShortFrames, error);
        ASSERT_FALSE(withoutHint.empty()) << error;
        const auto withHint = RenderPreset(path, fixture.forceCpu, kShortFrames, error, hint);
        ASSERT_FALSE(withHint.empty()) << error;

        EXPECT_GT(Compare(withoutHint, withHint).maxAbsolute, 32.0) << "pm_rhythm_conf did not reach the preset";
    }
    std::filesystem::remove(path);

    // A preset that does not mention pm_* renders the same bytes whatever they hold.
    const std::string control = std::string(PROJECTM_PRESET_TESTS_DIR) + kFixturePreset;
    if (std::filesystem::exists(control))
    {
        for (const bool forceCpu : {false, true})
        {
            std::string error;
            const auto withoutHint = RenderPreset(control, forceCpu, kShortFrames, error);
            ASSERT_FALSE(withoutHint.empty()) << error;
            const auto withHint = RenderPreset(control, forceCpu, kShortFrames, error, hint);
            ASSERT_FALSE(withHint.empty()) << error;
            EXPECT_EQ(withoutHint, withHint) << "a preset without pm_* changed with the rhythm values";
        }
    }
}

/**
 * @brief With the bars policy, the engine asks for the next preset on a downbeat, after the
 *        configured number of bars, rather than on its timer.
 *
 * Rendered through the C API with audio fed every frame, the way a host drives it: an
 * accented kick every beat at 120 BPM. Lives in this suite for its shared GL context.
 */
TEST_F(PerPixelGpuRenderTest, BarsPolicyRequestsTheSwitchOneBarAheadOnADownbeat)
{
    constexpr double kSampleRate = 44100.0;
    constexpr double kBpm = 120.0;
    constexpr uint32_t kBars = 4;
    constexpr int kFrames = 60 * 20;

    GLuint texture = 0;
    GLuint framebuffer = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    ASSERT_EQ(glCheckFramebufferStatus(GL_FRAMEBUFFER), static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

    auto* instance = projectm_create();
    ASSERT_NE(instance, nullptr);
    projectm_set_window_size(instance, kWidth, kHeight);
    projectm_set_preset_duration(instance, 3600.0);
    projectm_set_preset_switch_policy(instance, PROJECTM_PRESET_SWITCH_BARS, kBars);

    uint32_t bars = 0;
    projectm_preset_switch_policy policy = projectm_get_preset_switch_policy(instance, &bars);
    EXPECT_EQ(policy, PROJECTM_PRESET_SWITCH_BARS);
    EXPECT_EQ(bars, kBars);

    struct Requests
    {
        int count{0};
    } requests;
    projectm_set_preset_switch_requested_event_callback(
        instance, [](bool, void* userData) { static_cast<Requests*>(userData)->count++; }, &requests);

    int requestFrame = -1;
    bool requestOnDownbeat = false;
    int barsBeforeRequest = 0;
    std::vector<float> block;
    std::size_t sample = 0;
    for (int frame = 0; frame < kFrames && requestFrame < 0; frame++)
    {
        const auto until = static_cast<std::size_t>((frame + 1) * kSampleRate / 60.0);
        block.clear();
        for (; sample < until; sample++)
        {
            const double time = static_cast<double>(sample) / kSampleRate;
            const double beatTime = std::fmod(time - 0.1 + 60.0, 60.0 / kBpm);
            const auto beat = static_cast<long>(std::floor((time - 0.1) * kBpm / 60.0));
            const double level = time >= 0.1 ? (beat % 4 == 0 ? 0.9 : 0.5) : 0.0;
            const double kick = level * std::sin(2.0 * 3.14159265358979 * (50.0 * beatTime + 3.9 * (1.0 - std::exp(-beatTime / 0.03)))) *
                                std::exp(-beatTime / 0.09);
            block.push_back(static_cast<float>(kick));
            block.push_back(static_cast<float>(kick));
        }
        projectm_pcm_add_float(instance, block.data(), static_cast<unsigned int>(block.size() / 2), PROJECTM_STEREO);
        projectm_set_frame_time(instance, static_cast<double>(frame) / 60.0);
        projectm_opengl_render_frame_fbo(instance, framebuffer);

        projectm_rhythm_info info{};
        projectm_get_rhythm_info(instance, &info);
        if (info.bar != 0)
        {
            barsBeforeRequest++;
        }
        if (requests.count > 0)
        {
            requestFrame = frame;
            requestOnDownbeat = info.bar != 0;
            EXPECT_NEAR(info.bpm, kBpm, 1.0f);
        }
    }

    projectm_destroy(instance);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &texture);

    ASSERT_GE(requestFrame, 0) << "no switch was requested in " << kFrames / 60 << " s";
    EXPECT_TRUE(requestOnDownbeat) << "requested at frame " << requestFrame << ", not on a downbeat";
    // The request comes one bar early, on the downbeat before the one completing the bars;
    // the preset loaded in answer is held for that downbeat (BeatLockedSwitchTest).
    EXPECT_EQ(barsBeforeRequest, static_cast<int>(kBars) - 1) << "the request came one bar ahead of the downbeat completing the bars";
    EXPECT_EQ(requests.count, 1);
}

/**
 * @brief The Signature Series showcase presets for the pm_* variables render, and follow
 *        them: a known tempo (the hint) changes the picture.
 */
TEST_F(PerPixelGpuRenderTest, RhythmShowcasePresetsFollowTheRhythm)
{
    const FrameHook hint = [](projectm_handle instance, int frame) {
        if (frame == 0)
        {
            projectm_set_rhythm_hint(instance, 128.0f);
        }
    };

    for (const char* name : {"orbital_rave_beatlock.milk", "shader_swarm_onsets.milk"})
    {
        SCOPED_TRACE(name);
        const auto path = std::string(PROJECTM_CUSTOM_MILK_FIXED_DIR) + "/" + name;
        ASSERT_TRUE(std::filesystem::exists(path)) << path;

        std::string error;
        const auto withoutHint = RenderPreset(path, false, kShortFrames, error);
        ASSERT_FALSE(withoutHint.empty()) << error;
        const auto lit = std::count_if(withoutHint.begin(), withoutHint.end(), [](unsigned char value) { return value > 16; });
        EXPECT_GT(lit, static_cast<long>(withoutHint.size() / 50)) << "renders (nearly) black";

        const auto withHint = RenderPreset(path, false, kShortFrames, error, hint);
        ASSERT_FALSE(withHint.empty()) << error;
        EXPECT_GT(Compare(withoutHint, withHint).maxAbsolute, 16.0) << "does not react to the pm_* variables";
    }
}

/**
 * @brief The Weeks on Fire presets (presets/weeks/wof/) run their per-pixel code on the GPU,
 *        show a picture on their first frame, hold a mid level instead of saturating, and
 *        follow the pm_* variables.
 *
 * The first frame matters for soft cuts: the transition blends the new preset's output from
 * its first frame on, so a preset that needs its feedback to build up blends against black.
 * These presets draw their backdrop in the composite shader for that reason. Saturation is the
 * failure their first drafts had: light added in the warp shader every frame built up until
 * the picture was flat yellow or white.
 */
TEST_F(PerPixelGpuRenderTest, WeeksOnFirePresetsRender)
{
    // A steady 55 Hz bass tone, the same in both runs: it has no onsets, so without the hint
    // the tracker stays unsure and the presets fall back to bass_att, while with the hint the
    // kick lands on the beat. They scale their beat pulse with the bass level, so the
    // comparison needs some music playing (a silent render only shows the pulse's floor).
    static constexpr int samplesPerFrame = 44100 / 60;
    const FrameHook bassTone = [](projectm_handle instance, int frame) {
        std::vector<float> samples(samplesPerFrame);
        for (int i = 0; i < samplesPerFrame; i++)
        {
            const double t = static_cast<double>(frame * samplesPerFrame + i) / 44100.0;
            samples[static_cast<std::size_t>(i)] = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979 * 55.0 * t));
        }
        projectm_pcm_add_float(instance, samples.data(), samplesPerFrame, PROJECTM_MONO);
    };
    const FrameHook bassToneWithHint = [&bassTone](projectm_handle instance, int frame) {
        if (frame == 0)
        {
            projectm_set_rhythm_hint(instance, 128.0f);
        }
        bassTone(instance, frame);
    };
    // At 128 BPM a beat lasts 28.1 frames: frame 29 is just after the second one.
    constexpr int onBeatFrames = 29;

    // Colour channels only: alpha is opaque and would count as lit everywhere.
    const auto colorStats = [](const std::vector<unsigned char>& pixels, double& mean, double& litShare, double& saturatedShare) {
        double sum = 0.0;
        std::size_t lit = 0;
        std::size_t saturated = 0;
        std::size_t channels = 0;
        for (std::size_t i = 0; i < pixels.size(); i++)
        {
            if (i % 4 == 3)
            {
                continue;
            }
            sum += pixels[i];
            lit += pixels[i] > 16 ? 1 : 0;
            saturated += pixels[i] >= 250 ? 1 : 0;
            channels++;
        }
        mean = channels > 0 ? sum / static_cast<double>(channels) : 0.0;
        litShare = channels > 0 ? static_cast<double>(lit) / static_cast<double>(channels) : 0.0;
        saturatedShare = channels > 0 ? static_cast<double>(saturated) / static_cast<double>(channels) : 0.0;
    };

    // The whole folder, so a new preset is covered without being listed here.
    const std::filesystem::path wofDir = std::filesystem::path(PROJECTM_WEEKS_PRESETS_DIR) / "wof";
    ASSERT_TRUE(std::filesystem::is_directory(wofDir)) << wofDir.string();
    std::vector<std::filesystem::path> presets;
    for (const auto& entry : std::filesystem::directory_iterator(wofDir))
    {
        if (entry.path().extension() == ".milk")
        {
            presets.push_back(entry.path());
        }
    }
    std::sort(presets.begin(), presets.end());
    ASSERT_FALSE(presets.empty()) << "no presets in " << wofDir.string();

    for (const auto& preset : presets)
    {
        const auto name = preset.filename().string();
        const auto path = preset.string();
        SCOPED_TRACE(name);

        std::string reason;
        bool cpuSlice = false;
        EXPECT_TRUE(Lowers(path, reason, cpuSlice)) << "per-pixel code stays on the CPU: " << reason;

        std::string error;
        double mean = 0.0;
        double litShare = 0.0;
        double saturatedShare = 0.0;

        const auto firstFrame = RenderPreset(path, false, 1, error);
        ASSERT_FALSE(firstFrame.empty()) << error;
        colorStats(firstFrame, mean, litShare, saturatedShare);
        EXPECT_GT(litShare, 0.05) << "the first frame is (nearly) black; a soft cut into it would blend against black";

        const auto withoutHint = RenderPreset(path, false, kLongFrames, error);
        ASSERT_FALSE(withoutHint.empty()) << error;
        colorStats(withoutHint, mean, litShare, saturatedShare);
        std::cout << "[  RENDER  ] " << name << ": " << kLongFrames << " frames mean " << mean << ", lit "
                  << litShare * 100.0 << "%, saturated " << saturatedShare * 100.0 << "%\n";
        EXPECT_GT(mean, 6.0) << "renders (nearly) black";
        EXPECT_LT(mean, 160.0) << "renders washed out";
        EXPECT_LT(saturatedShare, 0.05) << "too much of the picture is clipped";

        const auto music = RenderPreset(path, false, onBeatFrames, error, bassTone);
        ASSERT_FALSE(music.empty()) << error;
        const auto musicWithHint = RenderPreset(path, false, onBeatFrames, error, bassToneWithHint);
        ASSERT_FALSE(musicWithHint.empty()) << error;
        const auto difference = Compare(music, musicWithHint);
        std::cout << "[  RENDER  ] " << name << ": tempo hint changes the frame by up to " << difference.maxAbsolute
                  << ", mean " << difference.meanAbsolute << "\n";
        EXPECT_GT(difference.maxAbsolute, 16.0) << "does not react to the pm_* variables";
    }
}
