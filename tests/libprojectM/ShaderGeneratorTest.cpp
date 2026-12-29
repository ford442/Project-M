/**
 * @file ShaderGeneratorTest.cpp
 * @brief Constructors and initial values in preset shaders (#428): matrices made from matrices, variables
 *        without an initializer and arrays filled from a flat list.
 *
 * The first part reads the generated GLSL and needs no device. The second renders presets on GL or
 * WebGPU (see TestDevice.hpp), so it covers GLSLGenerator and WGSLGenerator.
 */

#include "ExtensionTestEngine.hpp"

#include <GLSLGenerator.h>
#include <HLSLParser.h>
#include <HLSLTree.h>

#include <gtest/gtest.h>

#include <cstring>
#include <string>

using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Near;
using libprojectM::Test::ShaderLines;

// ---- Without a device ------------------------------------------------------------------------

namespace {

/** @brief The GLSL of a pixel shader with @p globals in front of it and @p body as its first statements. */
auto Glsl(const std::string& globals, const std::string& body, M4::GLSLGenerator::Version version = M4::GLSLGenerator::Version_300_ES) -> std::string
{
    const std::string source = globals + "\nvoid PS(float2 uv : TEXCOORD0, out float4 color : COLOR) {\n" + body + "\n}\n";
    M4::Allocator allocator;
    M4::HLSLTree tree(&allocator);
    M4::HLSLParser parser(&allocator, &tree);
    M4::GLSLGenerator generator;
    if (!parser.Parse("test.hlsl", source.c_str(), source.size()) ||
        !generator.Generate(&tree, M4::GLSLGenerator::Target_FragmentShader, version, "PS"))
    {
        ADD_FAILURE() << "does not transpile: " << source;
        return {};
    }
    return generator.GetResult();
}

auto Contains(const std::string& glsl, const std::string& text) -> testing::AssertionResult
{
    return glsl.find(text) != std::string::npos ? testing::AssertionSuccess()
                                                : testing::AssertionFailure() << "no '" << text << "' in:\n"
                                                                              << glsl;
}

} // namespace

TEST(ShaderGeneratorText, VariablesWithoutAnInitializerAreZero)
{
    const std::string globals = "struct Ray { float3 origin; float2 range[2]; int steps; };\n"
                                "static float level;\n"
                                "static float2 trail[2];\n";
    for (const auto version : {M4::GLSLGenerator::Version_300_ES, M4::GLSLGenerator::Version_330})
    {
        const auto glsl = Glsl(globals, "float a, b = 2, c; float3 v; int n; bool on; float2x2 m; float4 list[3]; Ray ray;\n"
                                        "for (int i; i < 2; i++) { float inner; a += inner; }\n"
                                        "color = float4(v, a + b + c + n + level + trail[1].x + list[2].y + m[1].x + ray.range[1].y + (on ? 1 : 0));",
                               version);
        for (const char* text : {"level = float(0)", "trail[2] = vec2[2](vec2(0), vec2(0))", "a = float(0)", "c = float(0)",
                                 "v = vec3(0)", "n = int(0)", "on = bool(0)", "m = mat2(0)", "list[3] = vec4[3](vec4(0), vec4(0), vec4(0))",
                                 "ray = Ray(vec3(0), vec2[2](vec2(0), vec2(0)), int(0))", "i = int(0)", "inner = float(0)"})
        {
            EXPECT_TRUE(Contains(glsl, text));
        }
    }
}

TEST(ShaderGeneratorText, HugeArraysAreNotWrittenOut)
{
    // Text a preset could otherwise make the generator repeat without end.
    std::string body = "float4 huge[100000];\n";
    for (int i = 0; i < 400; i++)
    {
        body += "float4x4 m" + std::to_string(i) + "[256];\n";
    }
    EXPECT_LT(Glsl("", body + "color = huge[1] + m399[1][1];").size(), 600000u);
}

TEST(ShaderGeneratorText, UniformsAndSamplersKeepTheirDeclaration)
{
    const auto glsl = Glsl("uniform float level;\nuniform float4 list[3];\nuniform sampler2D image;", "color = tex2D(image, uv) * level + list[1];");
    EXPECT_TRUE(Contains(glsl, "level;"));
    EXPECT_TRUE(Contains(glsl, "list[3];"));
    EXPECT_TRUE(Contains(glsl, "image;"));
}

// ---- On a device -----------------------------------------------------------------------------

class ShaderGeneratorRender : public libprojectM::Test::ExtensionRenderTest
{
protected:
    /** @brief The colour a composite shader gives the middle of the picture. */
    auto Color(const std::string& body, const std::string& globals = {}, const std::string& equations = {}) -> std::array<int, 3>
    {
        Engine().Load(ExtensionPresetHead() + equations + ShaderLines("comp_", globals + "shader_body {\n" + body + "\n}\n"));
        const auto frame = Engine().Render(2);
        EXPECT_TRUE(Engine().Failures().empty()) << Engine().Failures().front();
        EXPECT_EQ(Engine().Log().find("rror"), std::string::npos) << Engine().Log();
        return frame.At(0.5, 0.5);
    }
};

TEST_F(ShaderGeneratorRender, AMatrixFromALargerMatrixKeepsItsElements)
{
    // rot_s1 has a random angle per preset, so the constructor is compared with the cast, which worked.
    const std::string difference = "ret = abs(mul(float3(1, 0.5, -0.5), CTOR) - mul(float3(1, 0.5, -0.5), (float3x3)rot_s1)) + float3(0, length(mul(float3(1, 0, 0), CTOR)) * 0.5, 0);";
    std::string body = difference;
    for (auto at = body.find("CTOR"); at != std::string::npos; at = body.find("CTOR"))
    {
        body.replace(at, 4, "float3x3(rot_s1)");
    }
    EXPECT_TRUE(Near(Color(body), {0, 128, 0})) << "a rotation keeps the length of (1, 0, 0)";
}

TEST_F(ShaderGeneratorRender, AMatrixFromElementsOfAMatrixIsReadByRows)
{
    const std::string globals = "static const float2x2 part = float2x2(0.1, 0.2, 0.3, 0.4);\n";
    // (0.1 0.2 0.3) (0.4 0.5 0.6) (0.7 0.8 0.9)
    const std::string matrix = "float3x3 m = float3x3(part, 0.5, 0.6, 0.7, float2(0.8, 0.9));\n";
    EXPECT_TRUE(Near(Color(matrix + "ret = m[0];", globals), {26, 51, 77}));
    EXPECT_TRUE(Near(Color(matrix + "ret = m[1];", globals), {102, 128, 153}));
    EXPECT_TRUE(Near(Color(matrix + "ret = m[2];", globals), {179, 204, 230}));
}

TEST_F(ShaderGeneratorRender, VariablesWithoutAnInitializerAreZero)
{
    EXPECT_TRUE(Near(Color("float3 sum; float list[4]; float3x3 m; for (int i = 0; i < 4; i++) sum += list[i] + float3(0.1, 0.05, 0) + m[1]; ret = sum;"),
                     {102, 51, 0}));
}

TEST_F(ShaderGeneratorRender, AnArrayOfVectorsTakesAFlatList)
{
    // weeks/pair up gnothing knew nz: its composite shader did not compile.
    const std::string flat = "const float4 samples[3] = {0.1, 0.2, 0.3, 1,  0.2, 0.4, 0.6, 1,  float2(0.3, 0.6), 0.9, 1};\n";
    const std::string vectors = "static const float2 pair[2] = {float2(0.5, 0.25), float2(1, 0)};\n";
    EXPECT_TRUE(Near(Color("ret = samples[1].xyz;", flat), {51, 102, 153}));
    EXPECT_TRUE(Near(Color("ret = samples[2].xyz;", flat), {77, 153, 230}));
    EXPECT_TRUE(Near(Color("ret = float3(pair[0], pair[1].x);", vectors), {128, 64, 255}));
    EXPECT_TRUE(Near(Color("float weights[3] = {0, 0.5, 1}; ret = float3(weights[0], weights[1], weights[2]);"), {0, 128, 255}));
}
