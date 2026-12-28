#include "ParticleSystem.hpp"

#include "Constants.hpp"
#include "PerFrameContext.hpp"
#include "PerPixelMesh.hpp"
#include "PresetState.hpp"
#include "Utils.hpp"

#include <EngineContext.hpp>
#include <Logging.hpp>

#include <Renderer/ShaderCache.hpp>
#include <Renderer/ShaderPrelude.hpp>
#include <Renderer/TextureManager.hpp>

#include <projectm-eval.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace libprojectM {
namespace MilkdropPreset {

namespace Device = Renderer::Device;

namespace {

// Which of a particle's random numbers is which (RandomNumber()).
constexpr uint32_t AngleNumber = 0;
constexpr uint32_t ScreenXNumber = 1;
constexpr uint32_t ScreenYNumber = 2;
constexpr uint32_t InitNumbers = 16;
constexpr uint32_t PerParticleNumbers = InitNumbers + ParticleSystem::MaxRandCalls;

constexpr float TwoPi = 6.2831853f;
constexpr float RingRadius = 0.25f;
constexpr float DefaultSize = 0.01f;
constexpr float MaxTimeStep = 0.1f;
constexpr float MinPixels = 2.0f; //!< The smallest a sprite is drawn: below, it would blink as it moves.

// ---- Shaders. The WebGPU device draws with WGSL twins of the three below that name no state texture
// (scripts/generate_builtin_wgsl.py); it has no GPU path. ----

constexpr char ParticleVertexCommon[] = R"(
layout(std140) uniform _pm_particle_draw {
    mat4 vertex_transformation;
    vec4 particle_scale; // invAspectX, invAspectY, smallest size, state texture width
};

out vec2 fragment_tex_coord;
out vec4 fragment_color;

void PlaceParticle(vec4 motion, vec4 color, float size)
{
    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vec2 center = vec2(motion.x * 2.0 - 1.0, 1.0 - motion.y * 2.0);
    // A size of 1 is as wide as x from 0 to 1, which is 2 in clip space.
    vec2 offset = (corner * 2.0 - 1.0) * max(size, particle_scale.z);
    fragment_tex_coord = corner;
    fragment_color = color;
    gl_Position = vec4((center + offset) * particle_scale.xy, 0.0, 1.0) * vertex_transformation;
    if (!(color.a > 0.0 && size > 0.0))
    {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0); // Unborn or invisible: all corners in one point outside.
    }
}
)";

constexpr char ParticleBufferVertexMain[] = R"(
layout(location = 0) in vec4 particle_motion;
layout(location = 1) in vec4 particle_color;
layout(location = 2) in float particle_size;

void main()
{
    PlaceParticle(particle_motion, particle_color, particle_size);
}
)";

constexpr char ParticleStateVertexMain[] = R"(
uniform sampler2D state_motion;
uniform sampler2D state_color;
uniform sampler2D state_size;

void main()
{
    int width = int(particle_scale.w);
    ivec2 texel = ivec2(gl_InstanceID % width, gl_InstanceID / width);
    PlaceParticle(texelFetch(state_motion, texel, 0), texelFetch(state_color, texel, 0), texelFetch(state_size, texel, 0).x);
}
)";

constexpr char ParticleDotFragmentShader[] = R"(
in vec2 fragment_tex_coord;
in vec4 fragment_color;

out vec4 color;

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

void main()
{
    float dist = length(fragment_tex_coord * 2.0 - 1.0);
    color = Saturated(vec4(fragment_color.rgb, fragment_color.a * (1.0 - smoothstep(0.4, 1.0, dist))));
}
)";

constexpr char ParticleSpriteFragmentShader[] = R"(
in vec2 fragment_tex_coord;
in vec4 fragment_color;

uniform sampler2D texture_sampler;

out vec4 color;

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

void main()
{
    color = Saturated(texture(texture_sampler, fragment_tex_coord) * fragment_color);
}
)";

constexpr char FullscreenVertexShader[] = R"(
void main()
{
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Followed by the pp_ globals, the lowered equations and the generated prjm_load_*() functions.
constexpr char UpdateDeclarations[] = R"(
layout(std140) uniform _pm_particle_update {
    uvec4 particle_counts; // particles, texture width, clock now, clock before
    uvec4 particle_setup;  // seed, emitter
    vec4 particle_time;    // clock fraction now, before, life, dt
    vec4 particle_aspect;  // aspectX, aspectY
};

uniform sampler2D state_motion;
uniform sampler2D state_color;
uniform sampler2D state_size;

layout(location = 0) out vec4 out_motion;
layout(location = 1) out vec4 out_color;
layout(location = 2) out vec4 out_size;

uint prjm_mix(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float prjm_random(uint birth, uint number)
{
    return float(prjm_mix(birth + number)) * (1.0 / 4294967295.0);
}
)";

constexpr char UpdateMain[] = R"(
void prjm_load_inputs(uint birth, uint particle, float age)
{
    pp_id = float(particle);
    pp_count = float(particle_counts.x);
    pp_angle = prjm_random(birth, 0u) * 6.2831853;
    pp_life = particle_time.z;
    pp_age = age * pp_life;
    pp_dt = particle_time.w;
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    uint particle = uint(texel.y) * particle_counts.y + uint(texel.x);
    out_motion = vec4(0.0);
    out_color = vec4(0.0);
    out_size = vec4(0.0);

    float phase = float(particle + 1u) / float(particle_counts.x);
    float now = particle_time.x + phase;
    uint generation = particle_counts.z + uint(floor(now));
    uint before = particle_counts.w + uint(floor(particle_time.y + phase));
    if (particle >= particle_counts.x || generation == 0u)
    {
        return;
    }

    uint birth = prjm_mix(prjm_mix(prjm_mix(particle_setup.x) + particle) + generation);
    prjm_load_inputs(birth, particle, fract(now));

    if (generation != before)
    {
        pp_x = 0.5;
        pp_y = 0.5;
        if (particle_setup.y == 1u)
        {
            pp_x += 0.25 * cos(pp_angle);
            pp_y += 0.25 * sin(pp_angle);
        }
        else if (particle_setup.y == 2u)
        {
            pp_x += (prjm_random(birth, 1u) - 0.5) * particle_aspect.x;
            pp_y += (prjm_random(birth, 2u) - 0.5) * particle_aspect.y;
        }
        pp_vx = 0.0;
        pp_vy = 0.0;
        pp_r = 1.0;
        pp_g = 1.0;
        pp_b = 1.0;
        pp_a = 1.0;
        pp_size = 0.01;
        prjm_load_init_random(birth);
        prjm_particle_init();
    }
    else
    {
        vec4 motion = texelFetch(state_motion, texel, 0);
        vec4 color = texelFetch(state_color, texel, 0);
        pp_x = motion.x;
        pp_y = motion.y;
        pp_vx = motion.z;
        pp_vy = motion.w;
        pp_r = color.x;
        pp_g = color.y;
        pp_b = color.z;
        pp_a = color.w;
        pp_size = texelFetch(state_size, texel, 0).x;
    }

    // The inputs again: the init code may have changed them.
    prjm_load_inputs(birth, particle, fract(now));
    prjm_load_update_random(birth);
    prjm_particle_update();

    out_motion = vec4(pp_x, pp_y, pp_vx, pp_vy);
    out_color = vec4(pp_r, pp_g, pp_b, pp_a);
    out_size = vec4(pp_size, 0.0, 0.0, 1.0);
}
)";

/** @brief PCG's output permutation; prjm_mix() in GLSL. */
constexpr auto Mix(uint32_t value) -> uint32_t
{
    const uint32_t state = value * 747796405U + 2891336453U;
    const uint32_t word = ((state >> ((state >> 28U) + 4U)) ^ state) * 277803737U;
    return (word >> 22U) ^ word;
}

constexpr auto BirthKey(uint32_t seed, uint32_t particle, uint32_t generation) -> uint32_t
{
    return Mix(Mix(Mix(seed) + particle) + generation);
}

auto NumberOfBirth(uint32_t birth, uint32_t number) -> float
{
    return static_cast<float>(Mix(birth + number)) * (1.0f / 4294967295.0f);
}

/** @brief A GLSL function that loads a program's rand() values. */
auto LoadRandomFunction(const char* name, int calls, uint32_t firstNumber) -> std::string
{
    std::string text = std::string("void ") + name + "(uint birth)\n{\n";
    for (int call = 0; call < calls; call++)
    {
        text += std::string("    pp_") + PerPixelGlslLowering::ParticleRandPrefix + std::to_string(call) + " = prjm_random(birth, " +
                std::to_string(firstNumber + static_cast<uint32_t>(call)) + "u);\n";
    }
    return text + "}\n";
}

auto IsIdentifierCharacter(char character) -> bool
{
    return std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_';
}

/** @brief Wording for logs. */
auto BlockName(const ParticleSystemDesc& desc) -> std::string
{
    return "particles_" + std::to_string(desc.index);
}

} // namespace

/**
 * @brief One of a system's two programs in an evaluator context of its own.
 *
 * The CPU path runs it; the GPU path only reads its expression tree.
 */
class ParticleProgram
{
public:
    ParticleProgram(projectm_eval_mem_buffer globalMemory, PRJM_EVAL_F (*globalRegisters)[100])
        : m_context(projectm_eval_context_create(globalMemory, globalRegisters))
    {
    }

    ~ParticleProgram()
    {
        if (m_code != nullptr)
        {
            projectm_eval_code_destroy(m_code);
        }
        if (m_context != nullptr)
        {
            projectm_eval_context_destroy(m_context);
        }
    }

    ParticleProgram(const ParticleProgram&) = delete;
    auto operator=(const ParticleProgram&) -> ParticleProgram& = delete;

    /**
     * @brief Compiles equation code.
     * @return Why it was refused, or an empty string.
     */
    auto Compile(const std::string& code) -> std::string
    {
        const auto text = ParticleSystem::ReplaceRandCalls(code, m_randCalls);
        if (m_randCalls > ParticleSystem::MaxRandCalls)
        {
            return "calls rand() " + std::to_string(m_randCalls) + " times, above the limit of " + std::to_string(ParticleSystem::MaxRandCalls);
        }

        const auto registerVariable = [this](const std::string& name) {
            return projectm_eval_context_register_variable(m_context, name.c_str());
        };
        projectm_eval_context_reset_variables(m_context);
        for (const auto* name : PerPixelGlslLowering::ParticleVariables())
        {
            m_variables.push_back(registerVariable(name));
        }
        for (int bit = 0; bit < PerPixelUniforms::ScalarCount; bit++)
        {
            // "u_pp_time" is the uniform of the variable "time".
            m_scalars.at(bit) = registerVariable(PerPixelGlslLowering::ScalarUniformName(bit) + std::strlen("u_pp_"));
        }
        for (int index = 0; index < QVarCount; index++)
        {
            m_q.at(index) = registerVariable("q" + std::to_string(index + 1));
        }
        for (int call = 0; call < m_randCalls; call++)
        {
            m_random.push_back(registerVariable(PerPixelGlslLowering::ParticleRandPrefix + std::to_string(call)));
        }

        if (std::all_of(text.begin(), text.end(), [](unsigned char character) { return std::isspace(character) != 0; }))
        {
            return {};
        }
        m_code = projectm_eval_code_compile(m_context, text.c_str());
        if (m_code == nullptr)
        {
            int line{};
            int column{};
            const auto* message = projectm_eval_get_error(m_context, &line, &column);
            return std::string("does not compile: ") + (message != nullptr ? message : "unknown error");
        }
        return {};
    }

    [[nodiscard]] auto Code() const -> projectm_eval_code*
    {
        return m_code;
    }

    [[nodiscard]] auto RandCalls() const -> int
    {
        return m_randCalls;
    }

    /** @brief Loads what is the same for every particle of a frame. */
    void LoadFrame(const PerPixelUniforms& frame)
    {
        for (size_t index = 0; index < m_scalars.size(); index++)
        {
            *m_scalars.at(index) = static_cast<PRJM_EVAL_F>(frame.scalars.at(index));
        }
        for (size_t index = 0; index < m_q.size(); index++)
        {
            *m_q.at(index) = static_cast<PRJM_EVAL_F>(frame.q.at(index));
        }
    }

    /**
     * @brief Runs the program for one particle.
     * @param values The values of PerPixelGlslLowering::ParticleVariables(); the persistent ones are updated.
     * @param birth The particle's BirthKey().
     * @param firstNumber The number the first rand() call stands for.
     */
    void Run(std::array<float, 15>& values, uint32_t birth, uint32_t firstNumber)
    {
        if (m_code == nullptr)
        {
            return;
        }
        for (size_t index = 0; index < values.size(); index++)
        {
            *m_variables[index] = static_cast<PRJM_EVAL_F>(values.at(index));
        }
        for (size_t call = 0; call < m_random.size(); call++)
        {
            *m_random[call] = static_cast<PRJM_EVAL_F>(NumberOfBirth(birth, firstNumber + static_cast<uint32_t>(call)));
        }
        projectm_eval_code_execute(m_code);
        for (size_t index = 0; index < PerPixelGlslLowering::PersistentParticleVariables; index++)
        {
            values.at(index) = static_cast<float>(*m_variables[index]);
        }
    }

private:
    projectm_eval_context* m_context{};
    projectm_eval_code* m_code{};
    int m_randCalls{};
    std::vector<PRJM_EVAL_F*> m_variables;
    std::array<PRJM_EVAL_F*, PerPixelUniforms::ScalarCount> m_scalars{};
    std::array<PRJM_EVAL_F*, QVarCount> m_q{};
    std::vector<PRJM_EVAL_F*> m_random;
};

ParticleSystem::ParticleSystem(PresetState& presetState, ParticleSystemDesc desc)
    : m_desc(std::move(desc))
    , m_seed(EngineContext::Current().SeedFor(BlockName(m_desc).c_str()))
    , m_init(std::make_unique<ParticleProgram>(presetState.globalMemory, &presetState.globalRegisters))
    , m_perParticle(std::make_unique<ParticleProgram>(presetState.globalMemory, &presetState.globalRegisters))
{
}

ParticleSystem::~ParticleSystem()
{
    DestroyState();
    m_device->DestroyBuffer(m_instances);
}

auto ParticleSystem::ReplaceRandCalls(const std::string& code, int& calls) -> std::string
{
    constexpr std::string_view name{"rand"};
    const auto text = Utils::StripComments(code);
    const auto isSpace = [&text](size_t position) {
        return std::isspace(static_cast<unsigned char>(text[position])) != 0;
    };

    // Each '(' and the ')' that closes it, found once: a preset may open any number and close none.
    constexpr auto unclosed = std::string::npos;
    std::vector<size_t> closing(text.size(), unclosed);
    std::vector<size_t> open;
    for (size_t position = 0; position < text.size(); position++)
    {
        if (text[position] == '(')
        {
            open.push_back(position);
        }
        else if (text[position] == ')' && !open.empty())
        {
            closing[open.back()] = position;
            open.pop_back();
        }
    }

    calls = 0;
    std::string result;
    result.reserve(text.size());
    std::vector<bool> closesCall(text.size(), false);
    for (size_t position = 0; position < text.size(); position++)
    {
        const bool starts = position == 0 || !IsIdentifierCharacter(text[position - 1]);
        if (starts && text.size() - position > name.size() &&
            std::equal(name.begin(), name.end(), text.begin() + static_cast<std::ptrdiff_t>(position), [](char expected, char actual) {
                return std::tolower(static_cast<unsigned char>(actual)) == expected;
            }))
        {
            size_t parenthesis = position + name.size();
            while (parenthesis < text.size() && isSpace(parenthesis))
            {
                parenthesis++;
            }
            const auto close = parenthesis < text.size() && text[parenthesis] == '(' ? closing[parenthesis] : unclosed;
            size_t argument = parenthesis + 1;
            while (close != unclosed && argument < close && isSpace(argument))
            {
                argument++;
            }
            // Without an argument or a ')' it is not a valid call: it stays, and the compiler says so.
            if (close != unclosed && argument < close)
            {
                result += "(" + std::string(PerPixelGlslLowering::ParticleRandPrefix) + std::to_string(calls++) + "*max(1,floor(";
                closesCall[close] = true;
                position = parenthesis; // On into the argument, which may call rand() too.
                continue;
            }
        }
        result += text[position];
        if (closesCall[position])
        {
            result += "))";
        }
    }
    return result;
}

auto ParticleSystem::RandomNumber(uint32_t seed, uint32_t particle, uint32_t generation, uint32_t number) -> float
{
    return NumberOfBirth(BirthKey(seed, particle, generation), number);
}

void ParticleSystem::Refuse(const std::string& reason)
{
    LOG_WARN("[MilkdropPreset] [pm_ext] " + BlockName(m_desc) + " is not rendered: " + reason);
    m_enabled = false;
    m_onGpu = false;
    m_updateShader.reset();
    DestroyState();
}

void ParticleSystem::Compile(const PresetState& presetState)
{
    m_enabled = true;
    m_count = m_desc.count;

    for (const auto& [program, code, name] : {std::tuple{m_init.get(), &m_desc.initCode, "init"}, std::tuple{m_perParticle.get(), &m_desc.perParticleCode, "per_particle"}})
    {
        const auto error = program->Compile(*code);
        if (!error.empty())
        {
            Refuse(std::string("its ") + name + " code " + error);
            return;
        }
    }

    if (!m_desc.texture.empty())
    {
        m_hasSprite = presetState.renderContext.textureManager->FindTexture(m_desc.texture).has_value();
        if (!m_hasSprite)
        {
            LOG_WARN("[MilkdropPreset] [pm_ext] " + BlockName(m_desc) + "_texture=" + m_desc.texture + " was not found: the particles are round dots.");
        }
    }

    if (!PerPixelGlslLowering::Available())
    {
        StartCpu("this build uses a projectM-Eval that does not expose its expression tree");
        return;
    }

    // Lowered for the CPU path too: what a preset may do does not depend on the device.
    const auto lowering = PerPixelGlslLowering::LowerParticles(m_init->Code(), m_perParticle->Code());
    if (!lowering.lowered)
    {
        Refuse(lowering.reason);
        return;
    }
    if (PerPixelGlslLowering::ForcedToCpu())
    {
        StartCpu("PROJECTM_PER_PIXEL_EVAL=cpu / perPixelEval=cpu");
        return;
    }
    if (m_device->ShadingLanguage().language == Device::ShaderLanguage::Wgsl)
    {
        StartCpu("the WebGPU device runs equations on the CPU");
        return;
    }
    if (!CreateState(Device::TextureFormat::RGBA32F) && !CreateState(Device::TextureFormat::RGBA16F))
    {
        StartCpu("the device cannot render to float textures");
        return;
    }
    if (!StartGpu(lowering.glsl, presetState.renderContext.deferShaderLink))
    {
        StartCpu("its update shader does not compile");
    }
}

auto ParticleSystem::StartGpu(const std::string& equations, bool defer) -> bool
{
    std::string source = Renderer::kShaderPrelude;
    source += UpdateDeclarations;
    for (const auto* name : PerPixelGlslLowering::ParticleVariables())
    {
        source += std::string("float pp_") + name + ";\n";
    }
    for (int call = 0; call < std::max(m_init->RandCalls(), m_perParticle->RandCalls()); call++)
    {
        source += std::string("float pp_") + PerPixelGlslLowering::ParticleRandPrefix + std::to_string(call) + ";\n";
    }
    source += LoadRandomFunction("prjm_load_init_random", m_init->RandCalls(), InitNumbers);
    source += LoadRandomFunction("prjm_load_update_random", m_perParticle->RandCalls(), PerParticleNumbers);
    source += equations;
    source += UpdateMain;

    try
    {
        m_updateShader = std::make_unique<Renderer::Shader>();
        const auto layout = Device::BindGroupLayoutDesc{}.AddTexture("state_motion", 0).AddTexture("state_color", 1).AddTexture("state_size", 2);
        const auto vertexShader = std::string(Renderer::kShaderPrelude) + FullscreenVertexShader;
        if (defer)
        {
            m_updateShader->BeginCompileProgram(vertexShader, source, layout);
        }
        else
        {
            m_updateShader->CompileProgram(vertexShader, source, layout);
        }
    }
    catch (const Renderer::ShaderException& ex)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] " + BlockName(m_desc) + ": " + ex.message());
        m_updateShader.reset();
        return false;
    }
    m_onGpu = true;
    m_vertexInput.Set({});
    return true;
}

void ParticleSystem::StartCpu(const std::string& reason)
{
    m_onGpu = false;
    m_updateShader.reset();
    DestroyState();
    if (m_count > MaxCpuCount)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] " + BlockName(m_desc) + "_count=" + std::to_string(m_count) + " reduced to " +
                 std::to_string(MaxCpuCount) + ": the particles run on the CPU (" + reason + ").");
        m_count = MaxCpuCount;
    }
    m_particles.assign(static_cast<size_t>(m_count), {});
    const Device::BufferDesc desc{Device::BufferKind::Vertex, m_particles.size() * sizeof(Particle), Device::BufferUsage::StreamDraw};
    m_device->DestroyBuffer(m_instances);
    m_instances = m_device->CreateBuffer(desc, m_particles.data());
    Device::VertexInputDesc input;
    input.vertexBuffers[0] = m_instances;
    input.vertexBuffers[1] = m_instances;
    input.vertexBuffers[2] = m_instances;
    m_vertexInput.Set(input);
}

auto ParticleSystem::IsCompilePending() const -> bool
{
    return m_updateShader && m_updateShader->IsCompilePending();
}

auto ParticleSystem::IsCompileComplete() const -> bool
{
    return !m_updateShader || m_updateShader->IsCompileComplete();
}

void ParticleSystem::FinishCompile()
{
    if (!IsCompilePending())
    {
        return;
    }
    try
    {
        m_updateShader->FinishCompileProgram();
    }
    catch (const Renderer::ShaderException& ex)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] " + BlockName(m_desc) + ": " + ex.message());
        StartCpu("its update shader does not compile");
    }
}

auto ParticleSystem::CreateState(Device::TextureFormat motionFormat) -> bool
{
    // As square as the count allows. Rows without particles are left out.
    m_stateWidth = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(m_count))));
    m_stateHeight = (m_count + m_stateWidth - 1) / m_stateWidth;

    const std::array<Device::TextureFormat, 3> formats{motionFormat, Device::TextureFormat::RGBA16F, Device::TextureFormat::R16F};
    bool complete = true;
    for (auto& image : m_state)
    {
        Device::RenderTargetDesc target;
        target.label = "particle state";
        for (size_t index = 0; index < formats.size(); index++)
        {
            Device::TextureDesc desc;
            desc.width = m_stateWidth;
            desc.height = m_stateHeight;
            desc.format = formats.at(index);
            desc.sampling = Device::TextureSampling{Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge};
            image.textures.at(index) = m_device->CreateTexture(desc, nullptr);
            target.color.at(index) = image.textures.at(index);
        }
        image.target = m_device->CreateRenderTarget(target);
        complete = complete && m_device->ValidateRenderTarget(image.target).complete;
    }
    if (!complete)
    {
        DestroyState();
    }
    return complete;
}

void ParticleSystem::DestroyState()
{
    for (auto& image : m_state)
    {
        m_device->DestroyRenderTarget(image.target);
        for (const auto texture : image.textures)
        {
            m_device->DestroyTexture(texture);
        }
        image = {};
    }
}

void ParticleSystem::AdvanceClock(float time)
{
    // On the first frame the clock before is -1, so that the particle born at 0 is new.
    m_deltaTime = m_lastTime ? std::clamp(time - *m_lastTime, 0.0f, MaxTimeStep) : 0.0f;
    m_clockBefore = m_lastTime ? m_clock : m_clock - 1U;
    m_lastTime = time;

    m_clockFractionBefore = static_cast<float>(m_clockFraction);
    const double clock = m_clockFraction + static_cast<double>(m_deltaTime) / static_cast<double>(m_desc.life);
    const double whole = std::floor(clock);
    m_clock += static_cast<uint32_t>(whole);
    m_clockFraction = clock - whole;
}

void ParticleSystem::Update(const PresetState& presetState, const PerFrameContext& perFrameContext)
{
    if (!m_enabled)
    {
        return;
    }
    AdvanceClock(presetState.renderContext.time);
    const auto frame = PerPixelMesh::PerFrameValues(presetState, perFrameContext);
    if (m_onGpu)
    {
        UpdateOnGpu(frame, presetState.renderContext.aspectX, presetState.renderContext.aspectY);
    }
    else
    {
        UpdateOnCpu(frame, presetState.renderContext.aspectX, presetState.renderContext.aspectY);
    }
}

void ParticleSystem::UpdateOnGpu(const PerPixelUniforms& frame, float aspectX, float aspectY)
{
    auto& commands = m_device->Commands();
    const auto& source = m_state.at(m_current);
    m_current = 1 - m_current;

    Device::PipelineDesc pipeline;
    pipeline.shader = m_updateShader->Handle();
    pipeline.targetCount = 3;
    Device::SetPipeline(*m_device, pipeline);
    commands.SetVertexInput(m_vertexInput.Handle());

    Device::BindGroupDesc group;
    for (int unit = 0; unit < 3; unit++)
    {
        group.AddTexture({unit, Device::TextureTarget::Texture2D, source.textures.at(unit), {}});
    }
    commands.SetBindGroup(group, {});
    m_uniforms.Write(Renderer::ParticleUpdateUniforms{
        {static_cast<uint32_t>(m_count), static_cast<uint32_t>(m_stateWidth), m_clock, m_clockBefore},
        {m_seed, static_cast<uint32_t>(m_desc.emitter), 0U, 0U},
        {static_cast<float>(m_clockFraction), m_clockFractionBefore, m_desc.life, m_deltaTime},
        {aspectX, aspectY, 0.0f, 0.0f}});
    m_uniforms.Write(frame);

    commands.BeginRenderPass({.target = m_state.at(m_current).target, .viewport = Device::Rect{0, 0, m_stateWidth, m_stateHeight}, .dither = false, .label = "particle update"});
    commands.Draw(0, 3);
    commands.EndRenderPass();
}

void ParticleSystem::UpdateOnCpu(const PerPixelUniforms& frame, float aspectX, float aspectY)
{
    m_init->LoadFrame(frame);
    m_perParticle->LoadFrame(frame);

    // UpdateMain in C++, in single precision like there, so both paths agree on every birth.
    const auto count = static_cast<uint32_t>(m_count);
    const auto fraction = static_cast<float>(m_clockFraction);
    for (uint32_t index = 0; index < count; index++)
    {
        auto& particle = m_particles[index];
        const float phase = static_cast<float>(index + 1) / static_cast<float>(count);
        const float now = fraction + phase;
        const uint32_t generation = m_clock + static_cast<uint32_t>(std::floor(now));
        const uint32_t before = m_clockBefore + static_cast<uint32_t>(std::floor(m_clockFractionBefore + phase));
        if (generation == 0)
        {
            particle = {};
            continue;
        }

        const auto birth = BirthKey(m_seed, index, generation);
        const float angle = NumberOfBirth(birth, AngleNumber) * TwoPi;
        std::array<float, 15> values{}; // PerPixelGlslLowering::ParticleVariables()
        const auto loadInputs = [&] {
            values[9] = static_cast<float>(index);
            values[10] = static_cast<float>(count);
            values[11] = angle;
            values[12] = (now - std::floor(now)) * m_desc.life;
            values[13] = m_desc.life;
            values[14] = m_deltaTime;
        };
        loadInputs();
        if (generation != before)
        {
            values[0] = 0.5f;
            values[1] = 0.5f;
            if (m_desc.emitter == ParticleSystemDesc::Emitter::Ring)
            {
                values[0] += RingRadius * std::cos(angle);
                values[1] += RingRadius * std::sin(angle);
            }
            else if (m_desc.emitter == ParticleSystemDesc::Emitter::Screen)
            {
                values[0] += (NumberOfBirth(birth, ScreenXNumber) - 0.5f) * aspectX;
                values[1] += (NumberOfBirth(birth, ScreenYNumber) - 0.5f) * aspectY;
            }
            std::fill(values.begin() + 4, values.begin() + 8, 1.0f);
            values[8] = DefaultSize;
            m_init->Run(values, birth, InitNumbers);
            loadInputs();
        }
        else
        {
            std::copy(particle.motion.begin(), particle.motion.end(), values.begin());
            std::copy(particle.color.begin(), particle.color.end(), values.begin() + 4);
            values[8] = particle.size;
        }
        m_perParticle->Run(values, birth, PerParticleNumbers);

        std::copy(values.begin(), values.begin() + 4, particle.motion.begin());
        std::copy(values.begin() + 4, values.begin() + 8, particle.color.begin());
        particle.size = values[8];
    }

    m_device->UpdateBuffer(m_instances, {Device::BufferKind::Vertex, m_particles.size() * sizeof(Particle), Device::BufferUsage::StreamDraw}, m_particles.data());
}

auto ParticleSystem::DrawShader(const PresetState& presetState, bool sprite) -> std::shared_ptr<Renderer::Shader>
{
    if (m_drawShader)
    {
        return m_drawShader;
    }
    auto& cache = *presetState.renderContext.shaderCache;
    const auto key = std::string("milkdrop_particles_") + (m_onGpu ? "state" : "buffer") + (sprite ? "_sprite" : "_dot");
    m_drawShader = cache.Get(key);
    if (!m_drawShader)
    {
        const std::string prelude(Renderer::kShaderPrelude);
        auto shader = std::make_shared<Renderer::Shader>();
        shader->CompileProgram(prelude + ParticleVertexCommon + (m_onGpu ? ParticleStateVertexMain : ParticleBufferVertexMain),
                               prelude + (sprite ? ParticleSpriteFragmentShader : ParticleDotFragmentShader),
                               Device::BindGroupLayoutDesc{}.AddTexture("state_motion", 0).AddTexture("state_color", 1).AddTexture("state_size", 2).AddTexture("texture_sampler", 3));
        cache.Insert(key, shader);
        m_drawShader = shader;
    }
    return m_drawShader;
}

void ParticleSystem::Draw(const PresetState& presetState)
{
    if (!m_enabled || !m_lastTime)
    {
        return;
    }

    Device::BindGroupDesc group;
    if (m_onGpu)
    {
        for (int unit = 0; unit < 3; unit++)
        {
            group.AddTexture({unit, Device::TextureTarget::Texture2D, m_state.at(m_current).textures.at(unit), {}});
        }
    }
    if (m_hasSprite)
    {
        // Looked up every frame, which keeps the texture from being purged.
        if (const auto texture = presetState.renderContext.textureManager->GetTexture(m_desc.texture).Texture())
        {
            group.AddTexture(texture->Binding(3, &m_spriteSampler));
        }
    }

    // The target's alpha stays as it is: the composite wrote the canvas's.
    using Device::BlendFactor;
    const auto destination = m_desc.blend == ParticleSystemDesc::Blend::Additive ? BlendFactor::One : BlendFactor::OneMinusSourceAlpha;
    Device::PipelineDesc pipeline;
    pipeline.shader = DrawShader(presetState, m_hasSprite)->Handle();
    pipeline.topology = Device::PrimitiveType::TriangleStrip;
    pipeline.WithBlend({true, {BlendFactor::SourceAlpha, destination, BlendFactor::Zero, BlendFactor::One}});
    if (!m_onGpu)
    {
        pipeline.vertexLayout.AddInstanceBuffer(0, 4, sizeof(Particle), offsetof(Particle, motion))
            .AddInstanceBuffer(1, 4, sizeof(Particle), offsetof(Particle, color))
            .AddInstanceBuffer(2, 1, sizeof(Particle), offsetof(Particle, size));
    }
    Device::SetPipeline(*m_device, pipeline);

    const auto& context = presetState.renderContext;
    m_uniforms.Write(Renderer::ParticleDrawUniforms{
        PresetState::orthogonalProjection,
        {context.invAspectX, context.invAspectY, MinPixels / static_cast<float>(std::max({context.viewportSizeX, context.viewportSizeY, 1})), static_cast<float>(m_stateWidth)}});

    auto& commands = m_device->Commands();
    commands.SetBindGroup(group, {});
    commands.SetVertexInput(m_vertexInput.Handle());
    commands.DrawInstanced(0, 4, m_count);
}

auto ParticleSystem::Enabled() const -> bool
{
    return m_enabled;
}

auto ParticleSystem::Count() const -> int
{
    return m_enabled ? m_count : 0;
}

auto ParticleSystem::OnGpu() const -> bool
{
    return m_onGpu;
}

auto ParticleSystem::Layer() const -> ParticleSystemDesc::Layer
{
    return m_desc.layer;
}

} // namespace MilkdropPreset
} // namespace libprojectM
