#include <gtest/gtest.h>

#include <MilkdropPreset/ShaderTranspiler.hpp>

#include <set>
#include <string>

namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

TEST(MilkdropShaderSampler, UnprefixedDeclaration)
{
    EXPECT_EQ(ShaderTranspiler::FindUnprefixedSamplers("sampler mytexture;\nshader_body { ret = tex2D(mytexture, uv).xyz; }"),
              std::set<std::string>({"mytexture"}));
}

TEST(MilkdropShaderSampler, WrapAndFilterPrefixesAreKept)
{
    // The texture manager extracts the wrap and filter mode from the name, as for "sampler_pw_noise".
    EXPECT_EQ(ShaderTranspiler::FindUnprefixedSamplers("sampler pw_noise;"), std::set<std::string>({"pw_noise"}));
}

TEST(MilkdropShaderSampler, TypedAndSpacedDeclarations)
{
    EXPECT_EQ(ShaderTranspiler::FindUnprefixedSamplers("sampler2D  first ;\nsampler3D\tsecond;\nsampler\nthird;"),
              std::set<std::string>({"first", "second", "third"}));
}

TEST(MilkdropShaderSampler, PrefixedDeclarationsAreIgnored)
{
    EXPECT_TRUE(ShaderTranspiler::FindUnprefixedSamplers("sampler sampler_noise_lq;\nsampler2D sampler_main;").empty());
}

TEST(MilkdropShaderSampler, NoDeclaration)
{
    // Uses of prefixed samplers, sampler_state blocks and function parameters aren't declarations of a texture.
    EXPECT_TRUE(ShaderTranspiler::FindUnprefixedSamplers("ret = tex2D(sampler_main, uv).xyz;").empty());
    EXPECT_TRUE(ShaderTranspiler::FindUnprefixedSamplers("sampler sampler_grad = sampler_state { Texture = <grad>; };").empty());
    EXPECT_TRUE(ShaderTranspiler::FindUnprefixedSamplers("float3 lookup(sampler s, float2 uv) { return tex2D(s, uv).xyz; }").empty());
    EXPECT_TRUE(ShaderTranspiler::FindUnprefixedSamplers("float3 mysampler;").empty());
}

TEST(MilkdropShaderSampler, MultipleDeclarations)
{
    EXPECT_EQ(ShaderTranspiler::FindUnprefixedSamplers("sampler a; sampler b;\nsampler a;"),
              std::set<std::string>({"a", "b"}));
}

TEST(MilkdropShaderSampler, UnprefixedSamplerIsRenamedEverywhere)
{
    std::string code = "sampler mytexture;\nshader_body { float mytexture2 = 1; ret = tex2D(mytexture, uv).xyz * mytexture2; }";
    ShaderTranspiler::PrefixSamplerNames(code);
    EXPECT_EQ(code, "sampler sampler_mytexture;\nshader_body { float mytexture2 = 1; ret = tex2D(sampler_mytexture, uv).xyz * mytexture2; }");
    EXPECT_EQ(ShaderTranspiler::GetReferencedSamplers(code).count("mytexture"), 1u);
}

TEST(MilkdropShaderSampler, PrefixedCodeIsUnchanged)
{
    const std::string original = "sampler sampler_noise_lq;\nshader_body { ret = tex2D(sampler_noise_lq, uv).xyz; }";
    std::string code = original;
    ShaderTranspiler::PrefixSamplerNames(code);
    EXPECT_EQ(code, original);
}

TEST(MilkdropShaderSampler, SamplerDeclaredThroughAMacroIsFound)
{
    // "base01" is a macro, not a texture: it must keep its name, and the sampler it stands for be declared.
    const std::string original = "#define base sampler_fw_main\n#define base01 base\nsampler base01;\n"
                                 "shader_body { ret = tex2D(base01, uv).xyz; }";
    std::string code = original;
    ShaderTranspiler::PrefixSamplerNames(code);
    EXPECT_EQ(code, original);

    const auto samplers = ShaderTranspiler::GetReferencedSamplers(code);
    EXPECT_EQ(samplers.count("fw_main"), 1u);
    EXPECT_EQ(samplers.count("base01"), 0u);
}
