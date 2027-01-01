#include "ShaderTranspiler.hpp"

#include "FeedbackBuffers.hpp"
#include "Utils.hpp"

#include <MilkdropStaticShaders.hpp>

#include <GLSLGenerator.h>
#include <HLSLParser.h>
#include <Renderer/Shader.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <regex>

namespace libprojectM {
namespace MilkdropPreset {
namespace ShaderTranspiler {

namespace {

auto IsIdentifierCharacter(char character) -> bool
{
    return std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_';
}

} // namespace

auto SamplerSearchCode(const std::string& program) -> std::string
{
    std::string code = program;
    if (program.find("#define") != std::string::npos)
    {
        M4::Allocator allocator;
        M4::HLSLTree tree(&allocator);
        M4::HLSLParser parser(&allocator, &tree);
        std::string expanded;
        if (parser.ApplyPreprocessor("", program.c_str(), program.size(), expanded))
        {
            code.append("\n").append(expanded);
        }
    }
    return Utils::StripComments(code);
}

auto FindUnprefixedSamplers(const std::string& code) -> std::set<std::string>
{
    const std::regex declaration(R"(\bsampler(?:2D|3D)?\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?:;|=\s*sampler_state\b))");

    std::set<std::string> names;
    for (auto match = std::sregex_iterator(code.begin(), code.end(), declaration); match != std::sregex_iterator(); ++match)
    {
        std::string name = (*match)[1].str();
        if (name.compare(0, 8, "sampler_") != 0)
        {
            names.insert(std::move(name));
        }
    }
    return names;
}

void PrefixSamplerNames(std::string& program)
{
    const std::string stripped = Utils::StripComments(program);
    for (const auto& name : FindUnprefixedSamplers(stripped))
    {
        const auto baseName = Utils::ToLower(name.length() > 3 && name.at(2) == '_' ? name.substr(3) : name);
        if (baseName == "main" || baseName == "blur1" || baseName == "blur2" || baseName == "blur3" ||
            std::regex_search(stripped, std::regex("#\\s*define\\s+" + name + "\\b"))) // A macro: its value is the name.
        {
            continue;
        }

        for (auto pos = program.find(name); pos != std::string::npos; pos = program.find(name, pos))
        {
            const auto end = pos + name.length();
            // The whole identifier, and not a member or swizzle (".name").
            if ((pos > 0 && (IsIdentifierCharacter(program.at(pos - 1)) || program.at(pos - 1) == '.')) ||
                (end < program.length() && IsIdentifierCharacter(program.at(end))))
            {
                pos = end;
                continue;
            }
            program.insert(pos, "sampler_");
            pos = end + 8;
        }
    }
}

auto GetReferencedSamplers(const std::string& program) -> std::set<std::string>
{
    std::set<std::string> samplerNames;

    // "main" should always be present.
    samplerNames.insert("main");

    // Without comments, so that commented-out sampler/texsize declarations are not matched.
    std::string const stripped = SamplerSearchCode(program);

    // Search for sampler usage
    auto found = stripped.find("sampler_", 0);
    while (found != std::string::npos)
    {
        found += 8;
        size_t const end = stripped.find_first_of(" ;,\n\r)", found);

        if (end != std::string::npos)
        {
            std::string const sampler = stripped.substr(static_cast<int>(found), static_cast<int>(end - found));
            // Skip "sampler_state", as it's a reserved word and not a sampler.
            if (sampler != "state")
            {
                samplerNames.insert(sampler);
            }
        }

        found = stripped.find("sampler_", found);
    }

    // Also search for texsize usage, some presets don't reference the sampler.
    found = stripped.find("texsize_", 0);
    while (found != std::string::npos)
    {
        found += 8;
        size_t const end = stripped.find_first_of(" ;,.\n\r)", found);

        if (end != std::string::npos)
        {
            std::string const sampler = stripped.substr(static_cast<int>(found), static_cast<int>(end - found));
            samplerNames.insert(sampler);
        }

        found = stripped.find("texsize_", found);
    }

    // As in MilkdropShader::GetReferencedSamplers(): the header's GetLastPass() and iLastPassTex.
    if (stripped.find("GetLastPass") != std::string::npos || stripped.find("iLastPassTex") != std::string::npos)
    {
        samplerNames.insert("lastpass");
    }

    return samplerNames;
}

auto MentionsMainTexture(const std::string& code) -> bool
{
    const auto lowerCase = Utils::ToLower(Utils::StripComments(code));
    constexpr std::array<const char*, 4> names{"_main", "getmain", "getpixel", "lastpass"};
    return std::any_of(names.begin(), names.end(), [&lowerCase](const char* name) { return lowerCase.find(name) != std::string::npos; });
}

auto ShaderTypeName(ShaderType type) -> const char*
{
    switch (type)
    {
        case ShaderType::WarpShader:
            return "warp";
        case ShaderType::RaymarchShader:
            return "raymarch";
        case ShaderType::MeshShader:
            return "mesh";
        case ShaderType::CompositeShader:
        default:
            return "composite";
    }
}

namespace {

// rad and ang per pixel, as the composite mesh has them at its vertices, for shaders without that
// mesh. They are used through macros, so a shader that does not use them pays nothing.
constexpr char ScreenPolarFunctions[] =
    "float _pm_rad(float2 p) { p = (p * 2.0 - 1.0) * _c0.xy; return length(p) / length(_c0.xy); }\n"
    "float _pm_ang(float2 p) { p = (p * 2.0 - 1.0) * _c0.xy; float a = atan2(p.y, p.x); return a < 0.0 ? a + 6.2831853 : a; }\n";

// What a target with 8 bits per channel stores: 0..1, and 0 for a NaN. Preset shaders write past
// both ends all the time, and feed what they wrote back, so a float target must hold the same.
// saturate() comes first, on the plain value: a comparison there keeps Mesa from fusing the preset's
// own arithmetic, which changes the last bit of 8-bit renders.
constexpr char OutputClampFunction[] =
    "float3 _prjm_unorm(float3 c) { c = saturate(c); return float3(c.x > 0.0 ? c.x : 0.0, c.y > 0.0 ? c.y : 0.0, c.z > 0.0 ? c.z : 0.0); }\n";

// What a warp shader adds before an 8-bit target rounds its output (Renderer::PresetWarpDitherAmplitude()):
// interleaved gradient noise on the pixel's place, the same for all channels, so grey stays grey.
constexpr char WarpDitherFunction[] =
    "float _prjm_dither(float2 p) { p = floor(p * _c7.xy) + _c1.y; return (frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))) - 0.5) * _c1.x; }\n";

} // namespace

auto HasOutputClamp(const std::string& glsl) -> bool
{
    return glsl.find("_prjm_unorm") != std::string::npos;
}

auto HasFeedbackOutputs(const std::string& glsl, const ShaderOptions& options) -> bool
{
    if (options.feedbackCount <= 1)
    {
        return true;
    }
    const int outputs = FeedbackBuffers::FirstOutput(options.feedbackCount) + options.feedbackCount - 1;
    return glsl.find("out vec4 rast_FragData[" + std::to_string(outputs) + "]") != std::string::npos;
}

void PreprocessPresetShader(ShaderType type, std::string& program, const ShaderOptions& options)
{
    const std::string shaderTypeString = ShaderTypeName(type);
    // The warp shader writes ret1..ret(writtenBuffers - 1) besides ret.
    const int writtenBuffers = options.writesFeedback ? options.feedbackCount : 1;
    const bool motionVectorOutput = FeedbackBuffers::HasMotionVectorOutput(writtenBuffers);

    if (program.length() <= 0)
    {
        throw Renderer::ShaderException("[MilkdropShader] Preset " + shaderTypeString + " shader is declared, but empty.");
    }

    size_t found;

    // Find "sampler_state" overrides and remove them first, as they're not supported by GLSL.
    // The logic isn't totally fool-proof, but should work in general.
    // Use a comment-stripped copy for searching so commented-out sampler_state blocks are skipped.
    // StripComments preserves string length, so positions map 1:1 to the original.
    std::string stripped = Utils::StripComments(program);
    found = stripped.find("sampler_state");
    while (found != std::string::npos)
    {
        auto const samplerStatePos = found;

        // Now go backwards and find the assignment
        found = stripped.rfind('=', found);
        auto startPos = found;

        // Find closing brace and semicolon
        found = stripped.find('}', found);
        found = stripped.find(';', found);

        // Only remove the range if it contains this sampler_state, so unrelated code never goes.
        if (startPos != std::string::npos && found != std::string::npos && found > samplerStatePos)
        {
            // From the program itself, then strip again, so positions keep mapping 1:1.
            program.erase(startPos, found - startPos);
            stripped = Utils::StripComments(program);
        }
        else
        {
            // No closing brace and semicolon.
            break;
        }

        found = stripped.find("sampler_state");
    }

    // replace shader_body with entry point function
    // Use the stripped copy so a commented-out shader_body is not matched.
    found = stripped.find("shader_body");
    if (found != std::string::npos)
    {
        if (type == ShaderType::WarpShader)
        {
            std::string signature = R"(
void PS(float4 _vDiffuse : COLOR,
        float4 _uv : TEXCOORD0,
        float2 _rad_ang : TEXCOORD1,
        out float4 _return_value : COLOR0)";
            if (motionVectorOutput)
            {
                signature.append(",\n        out float4 _mv_tex_coords : COLOR1");
            }
            for (int buffer = 1; buffer < writtenBuffers; buffer++)
            {
                const int output = FeedbackBuffers::FirstOutput(writtenBuffers) + buffer - 1;
                signature.append(",\n        out float4 _return_value" + std::to_string(buffer) + " : COLOR" + std::to_string(output));
            }
            signature.append(")\n");
            program.replace(int(found), 11, signature);
        }
        else if (type == ShaderType::MeshShader)
        {
            program.replace(int(found), 11, R"(
void PS(float4 _vDiffuse : COLOR,
        float2 _uv : TEXCOORD0,
        float3 _normal : TEXCOORD1,
        float3 _screen : TEXCOORD2,
        out float4 _return_value : COLOR)
)");
        }
        else
        {
            program.replace(int(found), 11, R"(
void PS(float4 _vDiffuse : COLOR,
        float2 _uv : TEXCOORD0,
        float2 _rad_ang : TEXCOORD1,
        out float4 _return_value : COLOR)
)");
        }
    }
    else
    {
        throw Renderer::ShaderException("[MilkdropShader] Preset " + shaderTypeString + " shader is missing \"shader_body\" entry point.");
    }

    // replace the "{" immediately following shader_body with some variable declarations
    found = program.find('{', found);
    if (found != std::string::npos)
    {
        std::string progMain = "{\nfloat3 ret = 0;\n";
        if (type == ShaderType::WarpShader)
        {
            for (int buffer = 1; buffer < writtenBuffers; buffer++)
            {
                progMain.append("float3 ret" + std::to_string(buffer) + " = 0;\n");
            }
            if (motionVectorOutput)
            {
                progMain.append("_mv_tex_coords.xy = _uv.xy;\n");
            }
        }
        else if (type == ShaderType::RaymarchShader)
        {
            // How much of the picture behind the pass its colour covers.
            progMain.append("float ret_alpha = 1;\n");
        }
        program.replace(int(found), 1, progMain);
    }
    else
    {
        throw Renderer::ShaderException("[MilkdropShader] Preset " + shaderTypeString + " shader has no opening braces.");
    }

    // replace "}" with return statement (this can probably be optimized for the GLSL conversion...)
    found = program.rfind('}');
    if (found != std::string::npos)
    {
        std::string progEnd = "_return_value = float4(_prjm_unorm(ret.xyz), 1.0);\n";
        if (type == ShaderType::RaymarchShader)
        {
            // Premultiplied, so the bilinear upscale of a low-resolution pass has clean edges.
            progEnd = "ret_alpha = _prjm_unorm(float3(ret_alpha, 0.0, 0.0)).x;\n"
                      "_return_value = float4(_prjm_unorm(ret.xyz) * ret_alpha, ret_alpha);\n";
        }
        if (type == ShaderType::WarpShader)
        {
            progEnd = "float _prjm_noise = _prjm_dither(_uv.zw);\n"
                      "_return_value = float4(_prjm_unorm(ret.xyz + _prjm_noise), 1.0);\n";
            for (int buffer = 1; buffer < writtenBuffers; buffer++)
            {
                const auto number = std::to_string(buffer);
                progEnd.append("_return_value").append(number).append(" = float4(_prjm_unorm(ret").append(number).append(".xyz + _prjm_noise), 1.0);\n");
            }
        }
        program.replace(int(found), 1, progEnd + "}\n");
    }
    else
    {
        throw Renderer::ShaderException("[MilkdropShader] Preset " + shaderTypeString + " shader has no closing brace.");
    }

    // Find matching closing brace and cut off excess text after shader's main function
    int bracesOpen = 1;
    size_t pos = found + 1;
    for (; pos < program.length() && bracesOpen > 0; ++pos)
    {
        switch (program.at(pos))
        {
            case '/':
                // Skip line comments until EoL to prevent false counting
                if (pos < program.length() - 1 && program.at(pos + 1) == '/')
                {
                    for (; pos < program.length(); ++pos)
                    {
                        if (program.at(pos) == '\n')
                        {
                            break;
                        }
                    }
                }
                // Skip block comments to prevent false counting
                else if (pos < program.length() - 1 && program.at(pos + 1) == '*')
                {
                    pos += 2;
                    for (; pos < program.length() - 1; ++pos)
                    {
                        if (program.at(pos) == '*' && program.at(pos + 1) == '/')
                        {
                            ++pos; // skip past '/'
                            break;
                        }
                    }
                }
                continue;

            case '{':
                bracesOpen++;
                continue;

            case '}':
                bracesOpen--;
                break;
            default:
                break;
        }
    }

    if (pos < program.length() - 1)
    {
        program.resize(pos);
    }

    std::string fullSource; //!< Full shader source before translation, includes all uniforms etc.

    // First copy the generic "header" into the shader. Includes uniforms and some defines
    // to unwrap the packed 4-element uniforms into single values.
    fullSource.append(MilkdropStaticShaders::Get()->GetPresetShaderHeader());

    if (options.feedbackCount > 1)
    {
        // Undefined in a player without the extension: a shader can test it with #ifdef.
        fullSource.append("#define PM_FEEDBACK_COUNT " + std::to_string(options.feedbackCount) + "\n");
    }

    if (type == ShaderType::WarpShader)
    {
        fullSource.append("#define rad _rad_ang.x\n"
                          "#define ang _rad_ang.y\n"
                          "#define uv _uv.xy\n"
                          "#define uv_orig _uv.zw\n");
    }
    else if (type == ShaderType::MeshShader)
    {
        // The vertex shader sends the pixel's place on the picture as x * w, y * w, w.
        fullSource.append(ScreenPolarFunctions)
            .append("#define uv _uv.xy\n"
                    "#define uv_orig (_screen.xy / _screen.z)\n"
                    "#define rad _pm_rad(_screen.xy / _screen.z)\n"
                    "#define ang _pm_ang(_screen.xy / _screen.z)\n"
                    "#define normal normalize(_normal)\n"
                    "#define mesh_color _vDiffuse.xyz\n");
    }
    else if (type == ShaderType::RaymarchShader)
    {
        fullSource.append("#define RAYMARCH_STEPS " + std::to_string(options.raymarchSteps) + "\n")
            .append(ScreenPolarFunctions)
            .append("#define rad _pm_rad(_uv.xy)\n"
                    "#define ang _pm_ang(_uv.xy)\n"
                    "#define uv _uv.xy\n"
                    "#define uv_orig _uv.xy\n"
                    "#define hue_shader _vDiffuse.xyz\n");
    }
    else
    {
        fullSource.append("#define rad _rad_ang.x\n"
                          "#define ang _rad_ang.y\n"
                          "#define uv _uv.xy\n"
                          "#define uv_orig _uv.xy\n"
                          "#define hue_shader _vDiffuse.xyz\n");
    }

    fullSource.append(OutputClampFunction);
    if (type == ShaderType::WarpShader)
    {
        fullSource.append(WarpDitherFunction);
    }
    fullSource.append(program);

    program = fullSource;
}

void RemoveSamplerAndTexSizeDeclarations(std::string& program)
{
    // Only blanks may follow the keyword: "\s" also matches a line break, so a comment ending with the
    // word "sampler" erased the whole line of code after it.
    Utils::EraseRegexMatches(program, "sampler", std::regex("sampler(2D|3D|)([ \\t]+|\\().*"));
    Utils::EraseRegexMatches(program, "float4", std::regex("float4\\s+texsize_.*"));
}

auto TexSizeBlock(const std::set<std::string>& texSizeDeclarations) -> std::string
{
    constexpr std::string_view prefix = "texsize_";
    std::set<std::string> names;
    for (const auto& declaration : texSizeDeclarations)
    {
        const auto start = declaration.find(prefix);
        if (start == std::string::npos)
        {
            continue;
        }
        auto end = start + prefix.size();
        while (end < declaration.size() && IsIdentifierCharacter(declaration.at(end)))
        {
            end++;
        }
        names.insert(declaration.substr(start, end - start));
    }
    if (names.empty())
    {
        return {};
    }

    std::string block = "cbuffer ";
    block.append(TexSizeBlockName).append("\n{\n");
    for (const auto& name : names)
    {
        block.append("    float4 ").append(name).append(";\n");
    }
    block.append("};\n");
    return block;
}

auto TexSizeBlockMembers(const std::string& glsl) -> std::vector<std::string>
{
    std::vector<std::string> members;
    // "uniform _pm_texsize {" (or "uniform _pm_texsize\n{"), never a member access.
    auto blockStart = glsl.find(std::string(" ").append(TexSizeBlockName));
    while (blockStart != std::string::npos)
    {
        const auto afterName = blockStart + 1 + TexSizeBlockName.size();
        if (afterName < glsl.size() && !IsIdentifierCharacter(glsl.at(afterName)))
        {
            break;
        }
        blockStart = glsl.find(std::string(" ").append(TexSizeBlockName), afterName);
    }
    if (blockStart == std::string::npos)
    {
        return members;
    }
    const auto open = glsl.find('{', blockStart);
    const auto close = open == std::string::npos ? std::string::npos : glsl.find('}', open);
    if (close == std::string::npos)
    {
        return members;
    }

    constexpr std::string_view prefix = "texsize_";
    auto start = glsl.find(prefix, open);
    while (start != std::string::npos && start < close)
    {
        auto end = start + prefix.size();
        while (end < close && IsIdentifierCharacter(glsl.at(end)))
        {
            end++;
        }
        members.push_back(glsl.substr(start, end - start));
        start = glsl.find(prefix, end);
    }
    return members;
}

namespace {

/**
 * @brief The steps TranspileToGlsl() and TranspileToWgsl() share: the HLSL preprocessor, the
 *        sampler/texsize declarations replaced with the given ones, and the parse into @a tree.
 */
auto ParsePresetShader(M4::HLSLParser& parser,
                       const std::string& preprocessedProgram,
                       const std::set<std::string>& samplerDeclarations,
                       const std::set<std::string>& texSizeDeclarations,
                       std::string& sourceOut,
                       std::string& errorOut) -> bool
{
    // Preprocess define macros
    std::string sourcePreprocessed;
    if (!parser.ApplyPreprocessor("", preprocessedProgram.c_str(), preprocessedProgram.size(), sourcePreprocessed))
    {
        errorOut = "Preprocessing failed.";
        return false;
    }

    RemoveSamplerAndTexSizeDeclarations(sourcePreprocessed);

    // Now insert the given declarations on top: the texsize inputs as one uniform block, the
    // samplers as plain uniforms (bind group entries).
    sourcePreprocessed.insert(0, TexSizeBlock(texSizeDeclarations));
    for (const auto& samplerDeclaration : samplerDeclarations)
    {
        sourcePreprocessed.insert(0, samplerDeclaration);
    }

    // Transpile from HLSL (aka preset shader aka DirectX shader) to GLSL (aka OpenGL shader lang)
    // First, parse HLSL into a tree
    if (!parser.Parse("", sourcePreprocessed.c_str(), sourcePreprocessed.size()))
    {
        errorOut = "HLSL parsing failed.\nPreprocessed source:\n" + sourcePreprocessed;
        return false;
    }

    sourceOut = std::move(sourcePreprocessed);
    return true;
}

} // namespace

auto TranspileToGlsl(const std::string& preprocessedProgram,
                     const std::set<std::string>& samplerDeclarations,
                     const std::set<std::string>& texSizeDeclarations,
                     M4::GLSLGenerator::Version generatorVersion,
                     std::string& glslOut,
                     std::string& errorOut) -> bool
{
    M4::GLSLGenerator generator;
    M4::Allocator allocator;

    M4::HLSLTree tree(&allocator);
    M4::HLSLParser parser(&allocator, &tree);

    std::string sourcePreprocessed;
    if (!ParsePresetShader(parser, preprocessedProgram, samplerDeclarations, texSizeDeclarations, sourcePreprocessed, errorOut))
    {
        return false;
    }

    // Then generate GLSL from the resulting parser tree
    if (!generator.Generate(&tree, M4::GLSLGenerator::Target_FragmentShader,
                            generatorVersion, "PS",
                            M4::GLSLGenerator::Options(M4::GLSLGenerator::Flag_AlternateNanPropagation)))
    {
        errorOut = "GLSL generating failed.\nPreprocessed source:\n" + sourcePreprocessed;
        return false;
    }

    glslOut = generator.GetResult();
    return true;
}

#ifdef PROJECTM_WGSL_EMIT
auto TranspileToWgsl(const std::string& preprocessedProgram,
                     const std::set<std::string>& samplerDeclarations,
                     const std::set<std::string>& texSizeDeclarations,
                     WgslShader& wgslOut,
                     std::string& errorOut) -> bool
{
    M4::WGSLGenerator generator;
    M4::Allocator allocator;

    M4::HLSLTree tree(&allocator);
    M4::HLSLParser parser(&allocator, &tree);

    std::string sourcePreprocessed;
    if (!ParsePresetShader(parser, preprocessedProgram, samplerDeclarations, texSizeDeclarations, sourcePreprocessed, errorOut))
    {
        return false;
    }

    // The same NaN-free multiply the GLSL path uses (Flag_AlternateNanPropagation).
    if (!generator.Generate(&tree, M4::WGSLGenerator::Target_FragmentShader, "PS",
                            M4::WGSLGenerator::Options(M4::WGSLGenerator::Flag_AlternateNanPropagation)))
    {
        errorOut = "WGSL generating failed: " + generator.GetError() + "\nPreprocessed source:\n" + sourcePreprocessed;
        return false;
    }

    wgslOut.code = generator.GetResult();
    wgslOut.reflection = generator.GetReflection();
    return true;
}
#endif

} // namespace ShaderTranspiler
} // namespace MilkdropPreset
} // namespace libprojectM
