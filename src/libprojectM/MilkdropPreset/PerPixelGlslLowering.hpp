#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct projectm_eval_code;

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief <tt>_pm_per_pixel</tt>: the per-frame values the GPU per-pixel code reads, the std140
 *        block PerPixelGlslLowering::PerPixelBlockDeclaration() declares, member for member.
 *
 * Bound to Renderer::UniformSlot::PerPixel (docs/RENDER_DEVICE.md "Uniform buffers").
 */
struct alignas(16) PerPixelUniforms {
    static constexpr const char* BlockName = "_pm_per_pixel";
    static constexpr int Slot = 2;         //!< Renderer::UniformSlot::PerPixel
    static constexpr int ScalarCount = 31; //!< The 16 Milkdrop scalars and the 15 pm_* variables.

    std::array<float, 4> seedTransforms{};    //!< u_pp_seed_transforms: zoom, zoomexp, rot, warp
    std::array<float, 32> q{};                //!< u_pp_q[8]: q1..q32
    std::array<float, 2> seedCenter{};        //!< u_pp_seed_center: cx, cy
    std::array<float, 2> seedDistance{};      //!< u_pp_seed_distance: dx, dy
    std::array<float, 2> seedStretch{};       //!< u_pp_seed_stretch: sx, sy
    std::array<float, ScalarCount> scalars{}; //!< u_pp_time ... u_pp_pm_*, by UniformFlags bit
};
static_assert(offsetof(PerPixelUniforms, q) == 16);
static_assert(offsetof(PerPixelUniforms, seedCenter) == 144);
static_assert(offsetof(PerPixelUniforms, seedDistance) == 152);
static_assert(offsetof(PerPixelUniforms, seedStretch) == 160);
static_assert(offsetof(PerPixelUniforms, scalars) == 168);
static_assert(sizeof(PerPixelUniforms) == 304);

/**
 * @brief Compiles a Milkdrop @c per_pixel_* program from the projectM-EvalLib
 *        expression tree into a GLSL ES 3.00 function.
 *
 * This is the compiler of the GPU per-pixel path (see @c docs/GPU_PERPIXEL_EVAL.md).
 * Instead of running the equations on all (meshX+1)*(meshY+1) vertices on the CPU every
 * frame, the same math is emitted into the warp vertex shader and evaluated per vertex on
 * the GPU.
 *
 * The program is handled one top-level statement at a time. A statement whose GPU result
 * could differ from the CPU evaluator's is not translated; it is *hoisted* instead:
 *  - it reads a variable that is written somewhere in the program but not yet assigned on
 *    this vertex. On the CPU that value carries over from the previous vertex (presets use
 *    this as an IIR filter, @c thresh), which independent GPU vertices cannot see,
 *  - it calls @c rand where the call does not run every time the statement does (the CPU
 *    draws from one Mersenne Twister, in vertex order). An unconditional @c rand call is
 *    made on the CPU on its own instead, and only its value is handed to the shader,
 *  - it touches @c megabuf / @c gmegabuf / @c reg00..reg99, or calls @c while,
 *    @c invsqrt (a 64-bit bit hack), @c loop with a non-constant or oversized bound, or a
 *    function this compiler does not know.
 *
 * Hoisted statements, and whatever they depend on, form a CpuSlice: the CPU runs just
 * those statements, with the evaluator's own nodes, for every vertex in vertex order, and
 * hands the values the shader needs over as per-vertex attributes. The shader runs
 * everything else. That is exact with respect to single-threaded CPU evaluation. If the
 * slice would keep more than MaxCpuShare of the per-vertex work on the CPU, or needs more
 * than MaxCpuValues values per vertex, the program is refused and the CPU evaluator stays
 * authoritative. A refusal always carries a human-readable reason so the HUD and the logs
 * can say *why* a preset stayed on the CPU.
 */
class PerPixelGlslLowering
{
public:
    /** @brief Bit flags telling the caller which per-frame uniforms the emitted code reads. */
    enum UniformFlags : std::uint32_t
    {
        UniformNone = 0u,
        UniformTime = 1u << 0u,
        UniformFps = 1u << 1u,
        UniformFrame = 1u << 2u,
        UniformProgress = 1u << 3u,
        UniformBass = 1u << 4u,
        UniformMid = 1u << 5u,
        UniformTreb = 1u << 6u,
        UniformBassAtt = 1u << 7u,
        UniformMidAtt = 1u << 8u,
        UniformTrebAtt = 1u << 9u,
        UniformMeshX = 1u << 10u,
        UniformMeshY = 1u << 11u,
        UniformPixelsX = 1u << 12u,
        UniformPixelsY = 1u << 13u,
        UniformAspectX = 1u << 14u,
        UniformAspectY = 1u << 15u,
        // Bits 16 and up: the pm_* musical-time variables, see RhythmUniformFlag().
    };

    /** @brief First UniformFlags bit used by the pm_* variables. */
    static constexpr std::uint32_t RhythmUniformFirstBit = 16u;

    /**
     * @brief UniformFlags bit of one pm_* variable.
     * @param index A RhythmVariables::Index.
     */
    static constexpr auto RhythmUniformFlag(int index) -> std::uint32_t
    {
        return 1u << (RhythmUniformFirstBit + static_cast<std::uint32_t>(index));
    }

    /**
     * @brief GLSL uniform name of one pm_* variable ("u_pp_" + its name).
     * @param index A RhythmVariables::Index.
     */
    static auto RhythmUniformName(int index) -> const std::string&;

    /**
     * @brief GLSL name of the read-only builtin of UniformFlags bit @a bit (u_pp_time, ...,
     *        u_pp_pm_*): PerPixelUniforms::scalars[bit].
     */
    static auto ScalarUniformName(int bit) -> const char*;

    /**
     * @brief The <tt>_pm_per_pixel</tt> block declaration every lowered program starts with.
     */
    static auto PerPixelBlockDeclaration() -> const std::string&;

    /**
     * @brief Largest number of per-vertex values a CpuSlice may hand to the shader.
     *
     * The values travel in the four warp-mesh attributes the CPU path fills with the ten
     * transform channels (locations 4-7), which the GPU path otherwise leaves unread. See
     * CpuValueAttributeLocation().
     */
    static constexpr int MaxCpuValues = 10;

    /**
     * @brief Largest share of the program's per-vertex work a CpuSlice may keep on the CPU.
     *
     * The slice runs on one thread, in vertex order. The OpenMP CPU path spreads the whole
     * program over the worker pool, four threads in the WASM build, so a slice holding more
     * than a quarter of the work would not be faster than the path it replaces.
     */
    static constexpr double MaxCpuShare = 0.25;

    /**
     * @brief The part of a per-pixel program that must run on the CPU, in vertex order.
     *
     * Holds pointers into the compiled program it was lowered from, and must not outlive it.
     * Execute() runs the evaluator's own nodes on that program's context, so the caller must
     * seed x, y, rad, ang and the ten transform channels on that context first, exactly as
     * the CPU evaluation loop does, and call it once per vertex in vertex order on one thread.
     */
    class CpuSlice
    {
    public:
        CpuSlice();
        ~CpuSlice();

        CpuSlice(const CpuSlice&) = delete;
        auto operator=(const CpuSlice&) -> CpuSlice& = delete;

        /**
         * @brief Runs the slice for one vertex.
         * @param values Receives ValueCount() floats, in attribute slot order.
         */
        void Execute(float* values) const;

        /** @brief Number of floats Execute() writes per vertex. May be zero. */
        auto ValueCount() const -> int;

        /** @brief Number of top-level statements the slice runs per vertex. */
        auto StatementCount() const -> int;

        /** @brief Number of rand() calls the slice makes per vertex for statements the shader runs. */
        auto RandCallCount() const -> int;

        /** @brief Estimated share of the whole program's per-vertex work the slice keeps. */
        auto CostShare() const -> double;

    private:
        friend class PerPixelGlslLowering;

        struct Step;
        std::vector<Step> m_steps; //!< Statements and rand() calls to run, in program order.
        int m_valueCount{};        //!< Floats written per vertex.
        int m_statementCount{};    //!< See StatementCount().
        int m_randCallCount{};     //!< See RandCallCount().
        double m_costShare{};      //!< See CostShare().
    };

    struct Result {
        bool lowered{false};      //!< True if @c glsl holds a usable translation.
        std::string reason;       //!< Why the program was refused. Empty on success.
        std::string glsl;         //!< GLSL ES 3.00 source: helpers, attributes plus @c prjm_per_pixel().
        std::uint32_t uniforms{}; //!< Bitwise OR of UniformFlags for the scalars actually read.
        std::uint32_t qVectors{}; //!< Bit N set if the emitted code reads q[4N..4N+3].

        //! Statements that stay on the CPU, or null when every vertex is independent.
        std::shared_ptr<const CpuSlice> cpuSlice;
        //! Why the statements in @c cpuSlice stay on the CPU. Empty without a slice.
        std::string cpuSliceReason;
    };

    /**
     * @brief Name of the generated entry point.
     *
     * The generated function has the signature
     * @code
     * void prjm_per_pixel(float x, float y, float rad, float ang,
     *                     inout vec4 transforms,    // zoom, zoomexp, rot, warp
     *                     inout vec2 warp_center,   // cx, cy
     *                     inout vec2 warp_distance, // dx, dy
     *                     inout vec2 stretch);      // sx, sy
     * @endcode
     * which matches the warp mesh vertex attributes the CPU path writes today.
     */
    static constexpr const char* EntryPointName = "prjm_per_pixel";

    /** @brief Largest @c loop() trip count that may be unrolled onto the GPU. */
    static constexpr int MaxLoopCount = 64;

    /**
     * @brief Translates a compiled per-pixel program into GLSL.
     * @param code The handle returned by @c projectm_eval_code_compile(). May be null. A
     *             returned CpuSlice executes this program's nodes and must not outlive it.
     * @return The translation, or a refusal with a reason.
     */
    static auto Lower(projectm_eval_code* code) -> Result;

    /**
     * @brief Vertex attribute location that carries CpuSlice value @a index.
     *
     * Values 0-1, 2-3 and 4-5 are the two components of the vec2 attributes at locations
     * 5, 6 and 7; values 6-9 are the vec4 at location 4. The narrow ones come first so the
     * common one- or two-value slice uploads eight bytes per vertex rather than sixteen.
     */
    static auto CpuValueAttributeLocation(int index) -> int;

    /**
     * @brief Builds the warp mesh vertex shader for one preset.
     *
     * The static shader carries two marker lines. This fills them in with either the
     * warp mesh vertex attributes (CPU path, @p generatedGlsl empty) or the generated
     * per-pixel function, its uniforms and the call that seeds and runs it (GPU path).
     *
     * @param generatedGlsl The @c Result::glsl of a successful lowering, or an empty
     *                      string to build the CPU-path shader.
     */
    static auto ComposeWarpVertexShader(const std::string& generatedGlsl) -> std::string;

    /**
     * @brief True when the current engine forces every preset onto the CPU path.
     *
     * The engine's PerPixelForceCpu render-path flag (EngineContext::RenderPathFlags()):
     * @c PROJECTM_PER_PIXEL_EVAL=cpu when the engine was created, or
     * projectm_set_render_path_flags(), which the WASM host maps from @c ?perPixelEval=cpu.
     * Mirrors the @c ?blurPath / @c ?copyPath ablation switches so one build can be A/B'd
     * against itself.
     */
    static auto ForcedToCpu() -> bool;

    /** @brief True if this build can inspect the evaluator's expression tree at all. */
    static auto Available() -> bool;

    /** @brief Whether the CPU may spread a per-pixel program's vertices over threads. */
    struct EvaluationOrder {
        bool parallel{false}; //!< Every vertex is independent: any split over threads gives the same values.
        std::string reason;   //!< Why the vertices must run in order on one thread. Empty when parallel.
    };

    /**
     * @brief Classifies a compiled per-pixel program for the CPU evaluation loop.
     *
     * The OpenMP loop gives each thread its own evaluation context, so a vertex sees what
     * earlier vertices *on its thread* left behind. That equals single-threaded evaluation
     * only when no vertex can observe another. The program must run in vertex order on one
     * thread when it:
     *  - reads a variable it also writes before assigning it on the vertex (the value carries
     *    over from the previous vertex; the per-vertex inputs x, y, rad, ang and the ten
     *    transform channels are re-seeded first, so they never carry),
     *  - touches @c megabuf / @c gmegabuf (megabuf is per context, gmegabuf is shared and
     *    written in vertex order) or @c reg00..reg99,
     *  - calls @c rand() (each context draws from its own stream, in the order it runs), or
     *  - calls anything whose effects this analysis does not know.
     *
     * Conservative: a read inside the same top-level statement as the assignment that
     * precedes it counts as a read before assignment. Without the evaluator's tree (an
     * installed projectM-Eval) every program is classified serial.
     *
     * @param code The handle returned by @c projectm_eval_code_compile(). Null means no
     *             per-pixel code, which is parallel.
     */
    static auto ClassifyEvaluationOrder(projectm_eval_code* code) -> EvaluationOrder;

    /** @brief A particle system's equations as GLSL, see LowerParticles(). */
    struct ParticleResult {
        bool lowered{false}; //!< True if @c glsl holds a usable translation.
        std::string reason;  //!< Which program was refused, and why. Empty on success.
        std::string glsl;    //!< Helpers, the _pm_per_pixel block and the two entry points.
    };

    /** @brief Entry point of a particle system's lowered init_ code: void, no parameters. */
    static constexpr const char* ParticleInitName = "prjm_particle_init";
    /** @brief Entry point of a particle system's lowered per_particle_ code: void, no parameters. */
    static constexpr const char* ParticleUpdateName = "prjm_particle_update";

    using ParticleVariableName = char[6]; //!< Characters, not pointers: a table of those would be writable data.

    /**
     * @brief The variables a particle's equations start with a value in, every time they run.
     *        In GLSL they are the globals <tt>pp_NAME</tt>, which the caller declares and fills.
     *
     * The persistent ones first (x, y, vx, vy, r, g, b, a, size), then the inputs.
     */
    static auto ParticleVariables() -> std::span<const ParticleVariableName>;
    static constexpr int PersistentParticleVariables = 9; //!< How many of ParticleVariables() a particle keeps.

    /**
     * @brief Prefix of the variables that stand for the equations' rand() calls: number N of a
     *        program is <tt>pmrandN</tt>, a value from 0 to 1 (ParticleSystem replaces the calls).
     */
    static constexpr const char* ParticleRandPrefix = "pmrand";

    /**
     * @brief Translates a particle system's equations for the shader that runs them once per particle.
     *
     * Unlike Lower() there is no CPU slice: a program with a statement the GPU cannot run
     * (memory, registers, a variable that carries over from another particle) is refused.
     *
     * @param initCode The compiled init_ code, or null for none.
     * @param perParticleCode The compiled per_particle_ code, or null for none.
     */
    static auto LowerParticles(projectm_eval_code* initCode, projectm_eval_code* perParticleCode) -> ParticleResult;

private:
    /** @brief LowerParticles() without its safety net for internal errors. */
    static auto LowerParticlePrograms(projectm_eval_code* initCode, projectm_eval_code* perParticleCode) -> ParticleResult;

    /** @brief Lower() without its safety net for internal errors. */
    static auto LowerProgram(projectm_eval_code* code) -> Result;

    /** @brief ClassifyEvaluationOrder() without its safety net for internal errors. */
    static auto ClassifyProgramOrder(projectm_eval_code* code) -> EvaluationOrder;
};

} // namespace MilkdropPreset
} // namespace libprojectM
