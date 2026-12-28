#include "MilkdropShader.hpp"

#include "AudioTextures.hpp"
#include "FeedbackBuffers.hpp"
#include "MeshLayers.hpp"
#include "PerFrameContext.hpp"
#include "PerPixelGlslLowering.hpp"
#include "PresetState.hpp"
#include "ShaderTranspiler.hpp"
#include "Utils.hpp"

#include <MilkdropStaticShaders.hpp>

#include <PreparedPreset.hpp>

#include <Renderer/FeedbackFormat.hpp>
#include <Renderer/ShaderPrelude.hpp>
#include <Renderer/ShaderTranspileCache.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <Logging.hpp>
#include <RandomSeed.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>

#include <algorithm>
#include <atomic>
#include <locale>
#include <set>
#include <string_view>

static_assert(std::string_view(libprojectM::Renderer::TexSizeUniforms::BlockName) == libprojectM::MilkdropPreset::ShaderTranspiler::TexSizeBlockName,
              "the transpiler declares the block MilkdropShader binds");

namespace libprojectM {
namespace MilkdropPreset {

using libprojectM::MilkdropPreset::MilkdropStaticShaders;

// The engine's random stream, not libc rand(): one sequence per engine, seeded with it.
static auto floatRand = []() { return static_cast<float>(RandomSeed::Next() % 7381) / 7380.0f; };

MilkdropShader::MilkdropShader(ShaderType type)
    : m_type(type)
    , m_randValues({floatRand(), floatRand(), floatRand(), floatRand()})
{
    unsigned int index = 0;
    do
    {
        for (int i = 0; i < 4; i++)
        {
            float const m_randTranslationMult = 1;
            float const rotMult = 0.9f * powf(static_cast<float>(index) / 8.0f, 3.2f);
            m_randTranslation[index].x = (floatRand() * 2 - 1) * m_randTranslationMult;
            m_randTranslation[index].y = (floatRand() * 2 - 1) * m_randTranslationMult;
            m_randTranslation[index].z = (floatRand() * 2 - 1) * m_randTranslationMult;
            m_randRotationCenters[index].x = floatRand() * 6.28f;
            m_randRotationCenters[index].y = floatRand() * 6.28f;
            m_randRotationCenters[index].z = floatRand() * 6.28f;
            m_randRotationSpeeds[index].x = (floatRand() * 2 - 1) * rotMult;
            m_randRotationSpeeds[index].y = (floatRand() * 2 - 1) * rotMult;
            m_randRotationSpeeds[index].z = (floatRand() * 2 - 1) * rotMult;
            index++;
        }
    } while (index < sizeof(m_randTranslation) / sizeof(m_randTranslation[0]));
}

namespace {

// How often TranspileHLSLShader() could use a prepared shader's speculative GLSL, and how often
// the declarations it actually built differed from the prediction. Test/diagnostic counters.
std::atomic<uint64_t> g_preparedGlslUsed{0};
std::atomic<uint64_t> g_preparedGlslMismatched{0};
std::atomic<uint64_t> g_renderThreadTranspiles{0};

auto IsRandomTextureName(const std::string& lowerCaseName, const std::locale& loc) -> bool
{
    return lowerCaseName.length() >= 6 &&
           lowerCaseName.substr(0, 4) == "rand" && std::isdigit(lowerCaseName.at(4), loc) && std::isdigit(lowerCaseName.at(5), loc);
}

// Mirrors TextureManager::GetRandomTexture() against the texture file snapshot: whether it returns
// a texture at all, and whether that texture could be a volume texture (which would change the
// declaration depending on which file the random pick lands on).
auto PredictRandomTexture(const std::string& randomName, const PresetPrepareContext& context) -> PredictedRandomTexture
{
    PredictedRandomTexture prediction;
    prediction.samplerName = randomName;

    std::string const lowerCaseName = Utils::ToLower(randomName);
    std::string prefix;
    if (lowerCaseName.length() > 7 && lowerCaseName.at(6) == '_')
    {
        prefix = lowerCaseName.substr(7);
    }

    for (const auto& file : context.textureFiles)
    {
        if (!prefix.empty() && file.substr(0, prefix.length()) != prefix)
        {
            continue;
        }
        prediction.resolved = true;
        if (context.volumeTextureNames.count(file) > 0)
        {
            prediction.predictable = false;
        }
    }

    return prediction;
}

#ifdef PROJECTM_WEBGPU
auto IsWgsl(Renderer::Device::IRenderDevice& device) -> bool
{
    return device.ShadingLanguage().language == Renderer::Device::ShaderLanguage::Wgsl;
}

// ShaderTranspiler::TranspileToWgsl(), plus the members of the texsize block in its order.
auto TranspileToWgsl(const std::string& program, const std::set<std::string>& samplerDeclarations, const std::set<std::string>& texSizeDeclarations,
                     std::string& code, std::vector<std::string>& texSizeMembers, std::string& error) -> bool
{
    ShaderTranspiler::WgslShader shader;
    if (!ShaderTranspiler::TranspileToWgsl(program, samplerDeclarations, texSizeDeclarations, shader, error))
    {
        return false;
    }
    code = std::move(shader.code);
    texSizeMembers.clear();
    for (const auto& binding : shader.reflection.bindings)
    {
        if (binding.sourceName == ShaderTranspiler::TexSizeBlockName)
        {
            for (const auto& member : binding.members)
            {
                texSizeMembers.push_back(member.name);
            }
        }
    }
    return true;
}
#endif

} // namespace

void MilkdropShader::LoadCode(const std::string& presetShaderCode, const ShaderTranspiler::ShaderOptions& options)
{
    LoadSource(AnalyzeCode(m_type, presetShaderCode, options));
}

void MilkdropShader::LoadSource(MilkdropShaderSource source)
{
    m_source = std::move(source);
    m_prepared.reset();
}

void MilkdropShader::LoadPrepared(PreparedMilkdropShader prepared)
{
    m_source = std::move(prepared.source);
    m_prepared.reset();
    // Kept for its speculative GLSL, or for the transpile cache state the load began with.
    if (prepared.transpiled || prepared.transpileCacheKey)
    {
        m_prepared = std::make_unique<PreparedMilkdropShader>(std::move(prepared));
    }
}

auto MilkdropShader::AnalyzeCode(ShaderType type, const std::string& presetShaderCode, const ShaderTranspiler::ShaderOptions& options) -> MilkdropShaderSource
{
    MilkdropShaderSource source;
    source.fragmentShaderCode = presetShaderCode;
    source.preprocessedCode = presetShaderCode;

    GetReferencedSamplers(source.preprocessedCode, source);
    PreprocessPresetShader(type, source.preprocessedCode, options);

    return source;
}

void MilkdropShader::PrepareTranspile(ShaderType type, PreparedMilkdropShader& shader,
                                      PredictedRandomTextures& randomTextures, const PresetPrepareContext& context)
{
    // This mirrors LoadTexturesAndCompile() followed by the declaration collection in
    // TranspileHLSLShader(). Keep the three in step: a divergence costs a render-thread
    // transpile (the declarations will not match), never a wrong shader.
    MilkdropShaderSource source = shader.source;
    bool predictable = true;
    std::set<std::string> samplerDeclarations;
    std::set<std::string> texSizeDeclarations;
    std::locale loc;

    // Iterate a copy: UpdateMaxBlurLevel() inserts into source.samplerNames, and only blur
    // names are ever inserted, which declare nothing here.
    const std::set<std::string> samplerNames = source.samplerNames;
    for (const auto& name : samplerNames)
    {
        std::string baseName = name;
        if (name.length() > 3 && name.at(2) == '_')
        {
            baseName = name.substr(3);
        }

        std::string const lowerCaseName = Utils::ToLower(baseName);

        // LoadTexturesAndCompile() takes these from the engine's AudioTextures: 2D, texsize_pm_*.
        if (shader.audioTextures)
        {
            if (const auto kind = AudioTextures::Find(name))
            {
                samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor(name, false));
                texSizeDeclarations.insert(Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor(std::string(AudioTextures::Name(*kind))));
                continue;
            }
        }

        // And these from its FeedbackBuffers.
        if (const auto buffer = FeedbackBuffers::Find(name, shader.feedbackCount))
        {
            samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor(name, false));
            texSizeDeclarations.insert(Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor(FeedbackBuffers::Name(*buffer)));
            continue;
        }

        // The main texture is the preset framebuffer's color attachment, always a 2D texture.
        if (lowerCaseName == "main" || lowerCaseName == "lastpass")
        {
            samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor(name, false));
            texSizeDeclarations.insert(Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor(lowerCaseName));
            continue;
        }

        if (lowerCaseName == "blur1")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur1, source);
            continue;
        }
        if (lowerCaseName == "blur2")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur2, source);
            continue;
        }
        if (lowerCaseName == "blur3")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur3, source);
            continue;
        }

        if (IsRandomTextureName(lowerCaseName, loc))
        {
            int randomSlot = -1;
            try
            {
                randomSlot = std::stoi(lowerCaseName.substr(4, 2));
            }
            catch (...)
            {
                randomSlot = -1; // Not a number: no slot, the texture is picked at random.
            }

            if (randomSlot >= 0 && randomSlot <= 15)
            {
                auto slot = randomTextures.find(randomSlot);
                if (slot == randomTextures.end())
                {
                    slot = randomTextures.emplace(randomSlot, PredictRandomTexture(name, context)).first;
                }

                const auto& prediction = slot->second;
                predictable = predictable && prediction.predictable;
                if (prediction.resolved)
                {
                    samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor(prediction.samplerName, false));
                    texSizeDeclarations.insert(Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor(prediction.samplerName));
                }
                else
                {
                    // An empty descriptor contributes empty declarations. (Not insert({}):
                    // that picks the initializer_list overload and inserts nothing.)
                    samplerDeclarations.insert(std::string());
                    texSizeDeclarations.insert(std::string());
                }
                continue;
            }
        }

        // TextureManager::GetTexture(): a loaded texture keeps its own type, anything it has to load
        // (from the callback, a file, or the placeholder) is 2D. Only the preloaded volume noise
        // textures are 3D.
        std::string const unqualifiedName = Renderer::TextureManager::UnqualifiedTextureName(name);
        bool const volumeTexture = context.volumeTextureNames.count(unqualifiedName) > 0;
        samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor(name, volumeTexture));
        texSizeDeclarations.insert(Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor(unqualifiedName));
    }

    // The blur textures of a freshly initialized preset are uncapped (BlurTexture::SetLevelCap()
    // only runs per frame), so every level the shader requires is declared.
    auto const blurLevel = static_cast<int>(source.maxBlurLevelRequired);
    for (int level = 1; level <= blurLevel; level++)
    {
        samplerDeclarations.insert(Renderer::TextureSamplerDescriptor::SamplerDeclarationFor("blur" + std::to_string(level), false));
    }

    const auto typeIndex = static_cast<size_t>(type);
    if (!predictable || (typeIndex < context.cachedGlsl.size() && context.cachedGlsl.at(typeIndex).has_value()))
    {
        return;
    }

    shader.samplerDeclarations = std::move(samplerDeclarations);
    shader.texSizeDeclarations = std::move(texSizeDeclarations);
    shader.transpiled = true;
#ifdef PROJECTM_WEBGPU
    if (context.wgsl)
    {
        shader.transpileSucceeded = TranspileToWgsl(shader.source.preprocessedCode, shader.samplerDeclarations, shader.texSizeDeclarations,
                                                    shader.glsl, shader.texSizeMembers, shader.transpileError);
        return;
    }
#endif
    shader.transpileSucceeded = ShaderTranspiler::TranspileToGlsl(shader.source.preprocessedCode,
                                                                  shader.samplerDeclarations, shader.texSizeDeclarations,
                                                                  MilkdropStaticShaders::Get()->GetGlslGeneratorVersion(),
                                                                  shader.glsl, shader.transpileError);
}

auto MilkdropShader::PreparedGlslUseCount() -> uint64_t
{
    return g_preparedGlslUsed.load();
}

auto MilkdropShader::PreparedGlslMismatchCount() -> uint64_t
{
    return g_preparedGlslMismatched.load();
}

auto MilkdropShader::RenderThreadTranspileCount() -> uint64_t
{
    return g_renderThreadTranspiles.load();
}

void MilkdropShader::LoadTexturesAndCompile(PresetState& presetState)
{
    std::locale loc;

    // Now request the textures and descriptors from the texture manager.
    for (const auto& name : m_source.samplerNames)
    {
        std::string baseName = name;
        if (name.length() > 3 && name.at(2) == '_')
        {
            baseName = name.substr(3);
        }

        std::string lowerCaseName = Utils::ToLower(baseName);

        // The engine's audio textures, in a preset that asked for them ([pm_ext] audio_tex=1, #398).
        // Anywhere else "pm_fft" stays an ordinary texture name.
        if (presetState.extensions.audioTextures && presetState.renderContext.audioTextures != nullptr &&
            AudioTextures::Find(name))
        {
            m_textureSamplerDescriptors.push_back(presetState.renderContext.audioTextures->Descriptor(name, *presetState.renderContext.textureManager));
            continue;
        }

        // The preset's extra feedback buffers ([pm_ext] feedback_count, #398 phase 5).
        if (const auto buffer = FeedbackBuffers::Find(name, presetState.extensions.feedbackCount))
        {
            m_feedbackDescriptors.push_back({*buffer, FeedbackBuffers::Descriptor(name, *buffer, presetState.feedbackTextures.at(*buffer - 1),
                                                                                  *presetState.renderContext.textureManager)});
            continue;
        }

        // The "main" and "blurX" textures are preset-specific and are not managed by TextureManager.
        if (lowerCaseName == "main")
        {
            Renderer::TextureSamplerDescriptor desc(presetState.mainTexture.lock(),
                                                    presetState.renderContext.textureManager->GetSampler(name),
                                                    name,
                                                    "main");
            m_mainTextureDescriptors.push_back(std::move(desc));
            continue;
        }

        // The previous shader pass's output (#229), or the main texture in the first pass.
        // Declared with the main texture, which is the same kind of 2D texture.
        if (lowerCaseName == "lastpass")
        {
            Renderer::TextureSamplerDescriptor desc(presetState.mainTexture.lock(),
                                                    presetState.renderContext.textureManager->GetSampler(name),
                                                    name,
                                                    "lastpass");
            m_lastPassDescriptors.push_back(std::move(desc));
            continue;
        }

        // A few presets directly use the (undocumented) sampler name.
        if (lowerCaseName == "blur1")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur1, m_source);
            continue;
        }
        if (lowerCaseName == "blur2")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur2, m_source);
            continue;
        }
        if (lowerCaseName == "blur3")
        {
            UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur3, m_source);
            continue;
        }

        // Random textures need special treatment.
        if (IsRandomTextureName(lowerCaseName, loc))
        {
            // First look up the random texture index in the preset state so the texture matches between warp and composite shaders
            int randomSlot = -1;
            try
            {
                randomSlot = std::stoi(lowerCaseName.substr(4, 2));
            }
            catch (...) // Ignore any conversion errors.
            {
                randomSlot = -1;
            }

            if (randomSlot >= 0 && randomSlot <= 15)
            {
                if (presetState.randomTextureDescriptors.find(randomSlot) != presetState.randomTextureDescriptors.end())
                {
                    // Use existing texture descriptor.
                    m_textureSamplerDescriptors.push_back(presetState.randomTextureDescriptors.at(randomSlot));
                    continue;
                }

                // Slot empty, request a new random texture.
                auto desc = presetState.renderContext.textureManager->GetRandomTexture(name);

                // Also store a copy in preset state!
                presetState.randomTextureDescriptors.insert({randomSlot, desc});

                m_textureSamplerDescriptors.push_back(std::move(desc));
                continue;
            }

            // Fall through if slot number is out of range and treat as normal texture.
        }

        auto desc = presetState.renderContext.textureManager->GetTexture(name);
        m_textureSamplerDescriptors.push_back(std::move(desc));
    }

    // Now that we have the textures, transpile the code.
    TranspileHLSLShader(presetState, m_source.preprocessedCode, presetState.renderContext.deferShaderLink, true);

    // Update blur texture level if shader was compiled successfully.
    if (!m_shader.IsCompilePending())
    {
        presetState.blurTexture.SetRequiredBlurLevel(m_source.maxBlurLevelRequired);
    }
}

auto MilkdropShader::IsCompilePending() const -> bool
{
    return m_shader.IsCompilePending();
}

auto MilkdropShader::IsCompileComplete() const -> bool
{
    return m_shader.IsCompileComplete();
}

void MilkdropShader::FinishCompile(PresetState& presetState)
{
    if (!m_shader.IsCompilePending())
    {
        return;
    }

    try
    {
        m_shader.FinishCompileProgram();
    }
    catch (const Renderer::ShaderException&)
    {
        if (!m_deferredLinkUsesCachedGlsl)
        {
            throw;
        }
        // What the non-deferred path does when cached GLSL fails to compile.
        LOG_WARN("[MilkdropShader] Cached transpiled GLSL failed to compile; re-transpiling " + std::string(m_type == ShaderType::WarpShader ? "warp" : "composite") + " shader");
        TranspileHLSLShader(presetState, m_source.preprocessedCode, false, false);
    }

    // Update blur texture level now the shader is known to have compiled.
    presetState.blurTexture.SetRequiredBlurLevel(m_source.maxBlurLevelRequired);
}

auto MilkdropShader::VertexTransformation() const -> const glm::mat4&
{
    // An extra pass renders upside down: see SetExtraPass().
    return m_extraPass ? PresetState::orthogonalProjectionFlipped : PresetState::orthogonalProjection;
}

auto MilkdropShader::TextureLayout() const -> Renderer::Device::BindGroupLayoutDesc
{
    Renderer::Device::BindGroupLayoutDesc layout;
    std::vector<std::string> shortNames;
    int unit{0};
    const auto add = [&](const Renderer::TextureSamplerDescriptor& descriptor) {
        const auto texture = descriptor.Texture();
        layout.AddTexture(descriptor.SamplerUniform(), unit, texture ? texture->Type() : Renderer::Device::TextureTarget::Texture2D);
        if (!descriptor.ShortSamplerUniform().empty())
        {
            shortNames.push_back(descriptor.ShortSamplerUniform());
        }
        unit++;
    };
    for (const auto& descriptor : m_mainTextureDescriptors)
    {
        add(descriptor);
    }
    for (const auto& descriptor : m_lastPassDescriptors)
    {
        add(descriptor);
    }
    for (int level = 1; level <= static_cast<int>(m_source.maxBlurLevelRequired); level++)
    {
        layout.AddTexture("sampler_blur" + std::to_string(level), unit);
        unit++;
    }
    for (const auto& feedback : m_feedbackDescriptors)
    {
        add(feedback.descriptor);
    }
    for (const auto& descriptor : m_textureSamplerDescriptors)
    {
        add(descriptor);
    }
    // The short name of a prefixed random texture ("sampler_rand00" for "rand00_smalltiled") was
    // never given a unit, so it reads unit 0, unless the shader samples that name itself.
    for (const auto& name : shortNames)
    {
        if (layout.UnitOf(name) < 0)
        {
            layout.AddTexture(name, 0);
        }
    }
    return layout;
}

void MilkdropShader::LoadVariables(const PresetState& presetState, const PerFrameContext& perFrameContext,
                                   const std::optional<Renderer::Device::TextureBinding>& unit0)
{
    // These are the inputs: http://www.geisswerks.com/milkdrop/milkdrop_preset_authoring.html#3f6

    auto floatTime = static_cast<float>(presetState.renderContext.time);
    auto timeSincePresetStartWrapped = floatTime - static_cast<float>(static_cast<int>(floatTime / 10000.0) * 10000);
    auto mipX = logf(static_cast<float>(presetState.renderContext.viewportSizeX)) / logf(2.0f);
    auto mipY = logf(static_cast<float>(presetState.renderContext.viewportSizeY)) / logf(2.0f);
    auto mipAvg = 0.5f * (mipX + mipY);

    BlurTexture::Values blurMin;
    BlurTexture::Values blurMax;
    BlurTexture::GetSafeBlurMinMaxValues(perFrameContext, blurMin, blurMax);

    MilkdropFrameUniforms& u = m_frameUniforms;

    u.randFrame = {floatRand(),
                   floatRand(),
                   floatRand(),
                   floatRand()};
    u.randPreset = {m_randValues[0],
                    m_randValues[1],
                    m_randValues[2],
                    m_randValues[3]};

    u.c[0] = {presetState.renderContext.aspectX,
              presetState.renderContext.aspectY,
              1.0f / presetState.renderContext.aspectX,
              1.0f / presetState.renderContext.aspectY};
    // The dither of _prjm_dither(): its width, and a shift that moves the pattern every frame. The cycle
    // is long because the last step to black takes a rare value: 1 * 0.98 rounds down once in 50 frames.
    u.c[1] = {Renderer::PresetWarpDitherAmplitude(presetState.renderContext.feedbackFormat, presetState.byteFeedback),
              5.588238f * static_cast<float>(presetState.renderContext.frame % 1024),
              0.0f,
              0.0f};
    u.c[2] = {timeSincePresetStartWrapped,
              presetState.renderContext.fps,
              static_cast<float>(presetState.renderContext.frame),
              presetState.renderContext.progress};
    u.c[3] = {presetState.audioData.bass,
              presetState.audioData.mid,
              presetState.audioData.treb,
              presetState.audioData.vol};
    u.c[4] = {presetState.audioData.bassAtt,
              presetState.audioData.midAtt,
              presetState.audioData.trebAtt,
              presetState.audioData.volAtt};
    u.c[5] = {blurMax[0] - blurMin[0],
              blurMin[0],
              blurMax[1] - blurMin[1],
              blurMin[1]};
    u.c[6] = {blurMax[2] - blurMin[2],
              blurMin[2],
              blurMin[0],
              blurMax[0]};
    u.c[7] = {static_cast<float>(presetState.renderContext.viewportSizeX),
              static_cast<float>(presetState.renderContext.viewportSizeY),
              1.0f / static_cast<float>(presetState.renderContext.viewportSizeX),
              1.0f / static_cast<float>(presetState.renderContext.viewportSizeY)};

    u.c[8] = {0.5f + 0.5f * cosf(floatTime * 0.329f + 1.2f),
              0.5f + 0.5f * cosf(floatTime * 1.293f + 3.9f),
              0.5f + 0.5f * cosf(floatTime * 5.070f + 2.5f),
              0.5f + 0.5f * cosf(floatTime * 20.051f + 5.4f)};

    u.c[9] = {0.5f + 0.5f * sinf(floatTime * 0.329f + 1.2f),
              0.5f + 0.5f * sinf(floatTime * 1.293f + 3.9f),
              0.5f + 0.5f * sinf(floatTime * 5.070f + 2.5f),
              0.5f + 0.5f * sinf(floatTime * 20.051f + 5.4f)};

    u.c[10] = {0.5f + 0.5f * cosf(floatTime * 0.0050f + 2.7f),
               0.5f + 0.5f * cosf(floatTime * 0.0085f + 5.3f),
               0.5f + 0.5f * cosf(floatTime * 0.0133f + 4.5f),
               0.5f + 0.5f * cosf(floatTime * 0.0217f + 3.8f)};

    u.c[11] = {0.5f + 0.5f * sinf(floatTime * 0.0050f + 2.7f),
               0.5f + 0.5f * sinf(floatTime * 0.0085f + 5.3f),
               0.5f + 0.5f * sinf(floatTime * 0.0133f + 4.5f),
               0.5f + 0.5f * sinf(floatTime * 0.0217f + 3.8f)};

    u.c[12] = {mipX,
               mipY,
               mipAvg,
               0};
    u.c[13] = {blurMin[1],
               blurMax[1],
               blurMin[2],
               blurMax[2]};

    // projectM's pm_* musical-time variables, as the per-frame code left them.
    auto rhythm = [&perFrameContext](RhythmVariables::Index index) {
        return static_cast<float>(perFrameContext.rhythm.Value(index));
    };
    u.c[14] = {rhythm(RhythmVariables::Bpm),
               rhythm(RhythmVariables::BeatPhase),
               rhythm(RhythmVariables::BeatPulse),
               rhythm(RhythmVariables::BarPhase)};
    u.c[15] = {rhythm(RhythmVariables::Onset),
               rhythm(RhythmVariables::OnsetLow),
               rhythm(RhythmVariables::OnsetMid),
               rhythm(RhythmVariables::OnsetHigh)};
    u.c[16] = {rhythm(RhythmVariables::Centroid),
               rhythm(RhythmVariables::Flatness),
               rhythm(RhythmVariables::Rms),
               rhythm(RhythmVariables::Confidence)};
    u.c[17] = {rhythm(RhythmVariables::BeatIndex),
               rhythm(RhythmVariables::Section),
               rhythm(RhythmVariables::SectionChange),
               static_cast<float>(m_passIndex)};


    std::array<glm::mat4, 24> tempMatrices{};

    // write matrices
    for (int i = 0; i < 20; i++)
    {
        glm::mat4 const rotationX = glm::rotate(glm::mat4(1.0f), m_randRotationCenters[i].x + m_randRotationSpeeds[i].x * floatTime, glm::vec3(1.0f, 0.0f, 0.0f));
        glm::mat4 const rotationY = glm::rotate(glm::mat4(1.0f), m_randRotationCenters[i].y + m_randRotationSpeeds[i].y * floatTime, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 const rotationZ = glm::rotate(glm::mat4(1.0f), m_randRotationCenters[i].z + m_randRotationSpeeds[i].z * floatTime, glm::vec3(0.0f, 0.0f, 1.0f));

        glm::mat4 const randomTranslation = glm::translate(glm::mat4(1.0f), glm::vec3(m_randTranslation[i].x, m_randTranslation[i].y, m_randTranslation[i].z));

        tempMatrices[i] = randomTranslation * rotationX;
        tempMatrices[i] = rotationZ * tempMatrices[i];
        tempMatrices[i] = rotationY * tempMatrices[i];
    }

    // the last 4 are totally random, each frame
    for (int i = 20; i < 24; i++)
    {
        glm::mat4 const rotationX = glm::rotate(glm::mat4(1.0f), floatRand() * 6.28f, glm::vec3(1.0f, 0.0f, 0.0f));
        glm::mat4 const rotationY = glm::rotate(glm::mat4(1.0f), floatRand() * 6.28f, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 const rotationZ = glm::rotate(glm::mat4(1.0f), floatRand() * 6.28f, glm::vec3(0.0f, 0.0f, 1.0f));

        glm::mat4 const randomTranslation = glm::translate(glm::mat4(1.0f), glm::vec3(floatRand(), floatRand(), floatRand()));

        tempMatrices[i] = randomTranslation * rotationX;
        tempMatrices[i] = rotationZ * tempMatrices[i];
        tempMatrices[i] = rotationY * tempMatrices[i];
    }

    // Each rot_* is a mat3x4 (HLSL float4x3): the first three columns of the 4x4 matrix.
    for (size_t i = 0; i < tempMatrices.size(); i++)
    {
        for (int column = 0; column < 3; column++)
        {
            for (int row = 0; row < 4; row++)
            {
                u.rot[i][column * 4 + row] = tempMatrices[i][column][row];
            }
        }
    }

    // "_q[a-h]" (_qa.x, _qa.y, _qa.z, _qa.w, _qb.x, _qb.y ... ) alias q[1-32]
    for (int i = 0; i < QVarCount; i += 4)
    {
        u.q[i / 4] = {static_cast<float>(presetState.frameQVariables[i]),
                      static_cast<float>(presetState.frameQVariables[i + 1]),
                      static_cast<float>(presetState.frameQVariables[i + 2]),
                      static_cast<float>(presetState.frameQVariables[i + 3])};
    }

    // One std140 block per draw, in the engine's ring (WebGPU: a dynamic offset).
    const auto range = m_uniforms.Ring().Write(&u, sizeof(u));

    // The textures and samplers, on the units TextureLayout() gives them (main, lastpass, blur,
    // the preset's own), and the frame block: one bind group (B1.4). Each group is created the
    // first time its textures appear, which is when its texsize uniforms are set.
    Renderer::Device::BindGroupDesc group;
    std::array<std::array<int, 2>, Renderer::Device::BindGroupDesc::MaxTextures> sizes{};
    int textureUnit{0};
    m_emptyUnits.clear();
    const auto add = [&](const Renderer::TextureSamplerDescriptor& desc) {
        if (const auto binding = desc.Binding(textureUnit))
        {
            const auto texture = desc.Texture();
            sizes.at(group.textureCount) = {texture->Width(), texture->Height()};
            group.AddTexture(*binding);
        }
        else
        {
            m_emptyUnits.push_back(textureUnit);
        }
        textureUnit++;
    };
    for (auto& desc : m_mainTextureDescriptors)
    {
        // Update main texture, swaps every frame.
        desc.Texture(presetState.mainTexture);
        add(desc);
    }
    for (auto& desc : m_lastPassDescriptors)
    {
        desc.Texture(m_lastPassTexture ? m_lastPassTexture : presetState.mainTexture.lock());
        add(desc);
    }
    presetState.blurTexture.AddBindings(textureUnit, m_source.maxBlurLevelRequired, group, m_emptyUnits);
    for (auto& feedback : m_feedbackDescriptors)
    {
        feedback.descriptor.Texture(presetState.feedbackTextures.at(feedback.buffer - 1));
        add(feedback.descriptor);
    }
    for (auto& desc : m_textureSamplerDescriptors)
    {
        if (desc.Empty())
        {
            desc.TryUpdate(*presetState.renderContext.textureManager);
        }
        add(desc);
    }

    // The warp mesh's main texture replaces whatever the shader has on unit 0.
    const Renderer::Device::TextureBinding* first{nullptr};
    for (uint8_t i = 0; i < group.textureCount; i++)
    {
        if (group.textures.at(i).unit == 0)
        {
            if (unit0)
            {
                group.textures.at(i) = *unit0;
            }
            first = &group.textures.at(i);
        }
    }
    if (first == nullptr && unit0)
    {
        group.AddTexture(*unit0);
        first = &group.textures.at(group.textureCount - 1);
    }
    // A sampler without a texture (one that failed to load, a capped blur level) was never given
    // a unit, so it read unit 0: its unit gets unit 0's texture and sampler.
    const Renderer::Device::TextureBinding unitZero = first != nullptr ? *first : Renderer::Device::TextureBinding{};
    for (const int unit : m_emptyUnits)
    {
        group.AddTexture({unit, unitZero.target, unitZero.texture, unitZero.sampler});
    }

    group.AddUniformBuffer({MilkdropFrameUniforms::Slot, range.buffer, 0, range.size, true});

    const std::array<uint32_t, 1> offsets{static_cast<uint32_t>(range.offset)};
    m_device->Commands().SetBindGroup(FindOrCreateBindGroup(group, sizes), offsets);
}

auto MilkdropShader::FindOrCreateBindGroup(const Renderer::Device::BindGroupDesc& desc,
                                           const std::array<std::array<int, 2>, Renderer::Device::BindGroupDesc::MaxTextures>& sizes) -> Renderer::Device::BindGroupHandle
{
    // A relink may change the texsize block (and resets what plain uniforms used to hold).
    if (m_shader.LinkCount() != m_bindGroupLinkCount)
    {
        DestroyBindGroups();
        m_bindGroupLinkCount = m_shader.LinkCount();
        m_texSizeValues.assign(m_texSizeMembers.size(), glm::vec4{});
    }

    m_bindGroupUses++;
    CachedBindGroup* oldest = &m_bindGroups.front();
    for (auto& cached : m_bindGroups)
    {
        if (cached.group.Valid() && cached.desc == desc && cached.sizes == sizes)
        {
            cached.lastUse = m_bindGroupUses;
            return cached.group;
        }
        if (!cached.group.Valid() || (oldest->group.Valid() && cached.lastUse < oldest->lastUse))
        {
            oldest = &cached;
        }
    }

    m_device->DestroyBindGroup(oldest->group);
    m_device->DestroyBuffer(oldest->texSizeBuffer);
    oldest->desc = desc;
    oldest->sizes = sizes;
    oldest->texSizeBuffer = {};
    oldest->lastUse = m_bindGroupUses;

    // The texsize of what each sampler reads, by member name; a later descriptor of the same
    // name (another wrap/filter mode of one texture) wins, as when these were plain uniforms.
    const auto setSize = [this](const std::string& name, const glm::vec4& size) {
        for (size_t member = 0; member < m_texSizeMembers.size(); member++)
        {
            if (m_texSizeMembers[member] == name)
            {
                m_texSizeValues[member] = size;
            }
        }
    };
    const auto setSizesOf = [&setSize](const Renderer::TextureSamplerDescriptor& descriptor) {
        if (const auto size = descriptor.TextureSize())
        {
            setSize(descriptor.SizeUniform(), *size);
            if (!descriptor.ShortSizeUniform().empty())
            {
                setSize(descriptor.ShortSizeUniform(), *size);
            }
        }
    };
    for (const auto* descriptors : {&m_mainTextureDescriptors, &m_lastPassDescriptors, &m_textureSamplerDescriptors})
    {
        for (const auto& descriptor : *descriptors)
        {
            setSizesOf(descriptor);
        }
    }
    for (const auto& feedback : m_feedbackDescriptors)
    {
        setSizesOf(feedback.descriptor);
    }

    auto groupDesc = desc;
    if (!m_texSizeValues.empty())
    {
        const size_t bytes = m_texSizeValues.size() * sizeof(glm::vec4);
        oldest->texSizeBuffer = m_device->CreateBuffer({Renderer::Device::BufferKind::Uniform, bytes, Renderer::Device::BufferUsage::StaticDraw},
                                                       m_texSizeValues.data());
        groupDesc.AddUniformBuffer({Renderer::TexSizeUniforms::Slot, oldest->texSizeBuffer, 0, bytes, false});
    }
    oldest->group = m_device->CreateBindGroup(groupDesc);

    return oldest->group;
}

void MilkdropShader::DestroyBindGroups()
{
    for (auto& cached : m_bindGroups)
    {
        m_device->DestroyBindGroup(cached.group);
        m_device->DestroyBuffer(cached.texSizeBuffer);
        cached = {};
    }
}

MilkdropShader::~MilkdropShader()
{
    DestroyBindGroups();
}

auto MilkdropShader::Shader() -> Renderer::Shader&
{
    return m_shader;
}

void MilkdropShader::SetExtraPass()
{
    m_extraPass = true;
}

auto MilkdropShader::ReferencesLastPass() const -> bool
{
    return std::any_of(m_source.samplerNames.begin(), m_source.samplerNames.end(), [](const std::string& name) {
        const std::string baseName = name.length() > 3 && name.at(2) == '_' ? name.substr(3) : name;
        return Utils::ToLower(baseName) == "lastpass";
    });
}

void MilkdropShader::SetPassIndex(int passIndex)
{
    m_passIndex = passIndex;
}

void MilkdropShader::SetLastPassTexture(std::shared_ptr<Renderer::Texture> texture)
{
    m_lastPassTexture = std::move(texture);
}

void MilkdropShader::PreprocessPresetShader(ShaderType type, std::string& program, const ShaderTranspiler::ShaderOptions& options)
{
    try
    {
        ShaderTranspiler::PreprocessPresetShader(type, program, options);
    }
    catch (const Renderer::ShaderException&)
    {
        LOG_DEBUG(std::string("[MilkdropShader] Failed ") + ShaderTranspiler::ShaderTypeName(type) + " shader code:\n" + program);
        throw;
    }
}

void MilkdropShader::GetReferencedSamplers(const std::string& program, MilkdropShaderSource& source)
{
    // Look up samplers referenced in the shader program
    source.samplerNames.clear();

    // "main" should always be present.
    source.samplerNames.insert("main");

    // Strip comments so that commented-out sampler/texsize declarations are not matched.
    std::string const stripped = Utils::StripComments(program);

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
                source.samplerNames.insert(sampler);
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
            // A sampler "XY_name" already provides texsize_name. When "name" itself looks
            // prefixed (e.g. "pm_depth_map"), loading it separately would strip that part too
            // and bind a different, usually missing, texture.
            bool const sizedByPrefixedSampler =
                sampler.length() > 3 && sampler.at(2) == '_' &&
                std::any_of(source.samplerNames.begin(), source.samplerNames.end(), [&sampler](const std::string& name) {
                    return name.length() == sampler.length() + 3 && name.at(2) == '_' && name.compare(3, std::string::npos, sampler) == 0;
                });
            if (!sizedByPrefixedSampler)
            {
                source.samplerNames.insert(sampler);
            }
        }

        found = stripped.find("texsize_", found);
    }

    {
        // Remove duplicate mentions or "randXX" names, keeping the long forms only (first one will determine the actual texture loaded).
        auto samplerName = source.samplerNames.begin();
        std::locale loc;
        while (samplerName != source.samplerNames.end())
        {
            std::string lowerCaseName = Utils::ToLower(*samplerName);
            if (lowerCaseName.length() == 6 &&
                lowerCaseName.substr(0, 4) == "rand" && std::isdigit(lowerCaseName.at(4), loc) && std::isdigit(lowerCaseName.at(5), loc))
            {
                auto additionalName = samplerName;
                additionalName++;
                if (additionalName != source.samplerNames.end())
                {
                    std::string addLowerCaseName = Utils::ToLower(*additionalName);
                    if (addLowerCaseName.length() > 7 &&
                        addLowerCaseName.substr(0, 6) == lowerCaseName &&
                        addLowerCaseName[6] == '_')
                    {
                        samplerName = source.samplerNames.erase(samplerName);
                    }
                }
            }
            samplerName++;
        }
    }

    // The header's GetLastPass() and iLastPassTex name sampler_lastpass without spelling it.
    if (stripped.find("GetLastPass") != std::string::npos || stripped.find("iLastPassTex") != std::string::npos)
    {
        source.samplerNames.insert("lastpass");
    }

    if (stripped.find("GetBlur3") != std::string::npos)
    {
        UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur3, source);
    }
    else if (stripped.find("GetBlur2") != std::string::npos)
    {
        UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur2, source);
    }
    else if (stripped.find("GetBlur1") != std::string::npos)
    {
        UpdateMaxBlurLevel(BlurTexture::BlurLevel::Blur1, source);
    }
    else
    {
        source.maxBlurLevelRequired = BlurTexture::BlurLevel::None;
    }
}

void MilkdropShader::TranspileHLSLShader(const PresetState& presetState, std::string& program, bool deferLink, bool useTranspileCache)
{
    // Consumed here whichever path compiles the shader, so the prepared GLSL is not kept alive.
    const std::unique_ptr<PreparedMilkdropShader> prepared = std::move(m_prepared);

#ifdef PROJECTM_WEBGPU
    const bool wgsl = IsWgsl(*m_device);
    std::vector<std::string> wgslTexSizeMembers;
#endif

    const std::string shaderTypeString = ShaderTranspiler::ShaderTypeName(m_type);

    // Collect unique samplers and texsize uniforms
    std::set<std::string> samplerDeclarations;
    std::set<std::string> texSizeDeclarations;
    for (const auto& desc : m_mainTextureDescriptors)
    {
        samplerDeclarations.insert(desc.SamplerDeclaration());
        texSizeDeclarations.insert(desc.TexSizeDeclaration());
    }
    for (const auto& desc : m_lastPassDescriptors)
    {
        samplerDeclarations.insert(desc.SamplerDeclaration());
        texSizeDeclarations.insert(desc.TexSizeDeclaration());
    }
    for (const auto& desc : presetState.blurTexture.GetDescriptorsForBlurLevel(m_source.maxBlurLevelRequired))
    {
        samplerDeclarations.insert(desc.SamplerDeclaration());
        // No texsize_blur1 etc.
    }
    for (const auto& feedback : m_feedbackDescriptors)
    {
        samplerDeclarations.insert(feedback.descriptor.SamplerDeclaration());
        texSizeDeclarations.insert(feedback.descriptor.TexSizeDeclaration());
    }
    for (const auto& desc : m_textureSamplerDescriptors)
    {
        samplerDeclarations.insert(desc.SamplerDeclaration());
        texSizeDeclarations.insert(desc.TexSizeDeclaration());
    }

    // A prepared load uses the key and cached GLSL captured when it began: the host may have ended
    // its cache load (and cleared the key) since. Only a load prepared and initialized in one call
    // reads the key now.
    // The cache holds one shader per preset and type: the warp and the composite shader, never an
    // extra pass or a [pm_ext] shader.
    const bool cacheable = !m_extraPass && (m_type == ShaderType::WarpShader || m_type == ShaderType::CompositeShader);
    const std::string cacheKey = !cacheable ? std::string()
#ifdef PROJECTM_WEBGPU
                                 : wgsl ? std::string() // It holds GLSL.
#endif
                                 : prepared && prepared->transpileCacheKey ? *prepared->transpileCacheKey
                                                                           : Renderer::GetTranspiledGlslCacheKey();
    const int shaderTypeInt = static_cast<int>(m_type);

    auto compileGlsl = [&](const std::string& glslCode) {
        m_texSizeMembers = ShaderTranspiler::TexSizeBlockMembers(glslCode);
        // The warp vertex shader carries this preset's per-pixel code when it was
        // compiled to GLSL, so it has to be composed rather than taken as-is.
        std::string vertexShader = m_type == ShaderType::WarpShader   ? PerPixelGlslLowering::ComposeWarpVertexShader(presetState.perPixelGpuGlsl)
                                   : m_type == ShaderType::MeshShader ? MeshLayers::VertexShader()
                                                                      : MilkdropStaticShaders::Get()->GetPresetCompVertexShader();
        if (m_extraPass && m_type == ShaderType::CompositeShader)
        {
            // The composite mesh is in clip space already (the warp pass flips with
            // vertex_transformation instead): an extra pass renders upside down.
            constexpr std::string_view clipSpace = "gl_Position = position;";
            auto const pos = vertexShader.find(clipSpace);
            if (pos != std::string::npos)
            {
                vertexShader.replace(pos, clipSpace.size(), "gl_Position = vec4(position.x, -position.y, position.zw);");
            }
        }
#ifdef PROJECTM_WEBGPU
        if (wgsl)
        {
            // The vertex shader is a built-in one, which the device knows by its GLSL.
            Renderer::Device::ShaderModuleDesc module;
            module.sources = {{Renderer::kShaderLanguage, vertexShader, {}}, {Renderer::Device::ShaderLanguage::Wgsl, {}, glslCode}};
            module.layout = TextureLayout();
            m_texSizeMembers = std::move(wgslTexSizeMembers);
            m_shader.BeginCompileProgram(std::move(module));
            if (!deferLink)
            {
                m_shader.FinishCompileProgram();
            }
            return;
        }
#endif
        if (deferLink)
        {
            // Errors surface in FinishCompile().
            m_shader.BeginCompileProgram(vertexShader, glslCode, TextureLayout());
        }
        else
        {
            m_shader.CompileProgram(vertexShader, glslCode, TextureLayout());
        }
    };

    m_deferredLinkUsesCachedGlsl = false;
    if (useTranspileCache && !cacheKey.empty())
    {
        std::optional<std::string> cachedGlsl = prepared && prepared->cachedGlsl ? std::move(prepared->cachedGlsl)
                                                                                 : Renderer::LookupTranspiledGlsl(cacheKey, shaderTypeInt);
        // GLSL cached by an engine from before the per-frame uniform block (B1.3) or the texsize
        // block declares those inputs as plain uniforms, which nothing sets any more: transpile
        // it again.
        if (cachedGlsl && (cachedGlsl->find(MilkdropFrameUniforms::BlockName) == std::string::npos || (cachedGlsl->find("texsize_") != std::string::npos && ShaderTranspiler::TexSizeBlockMembers(*cachedGlsl).empty())))
        {
            LOG_DEBUG("[MilkdropShader] Cached transpiled GLSL " + shaderTypeString + " shader predates the per-frame or texsize uniform block; re-transpiling");
            cachedGlsl.reset();
        }
        // Or by one that relied on the 8-bit render target to clamp its output.
        if (cachedGlsl && !ShaderTranspiler::HasOutputClamp(*cachedGlsl))
        {
            LOG_DEBUG("[MilkdropShader] Cached transpiled GLSL " + shaderTypeString + " shader does not clamp its output; re-transpiling");
            cachedGlsl.reset();
        }
        // Or by one that did not know feedback_count: it lacks the outputs for ret1 & co.
        if (cachedGlsl && m_type == ShaderType::WarpShader && !ShaderTranspiler::HasFeedbackOutputs(*cachedGlsl, presetState.ShaderOptions()))
        {
            LOG_DEBUG("[MilkdropShader] Cached transpiled GLSL warp shader has no feedback buffer outputs; re-transpiling");
            cachedGlsl.reset();
        }
        if (cachedGlsl)
        {
            try
            {
                LOG_TRACE("[MilkdropShader] Using cached transpiled GLSL " + shaderTypeString + " shader");
                compileGlsl(*cachedGlsl);
                m_deferredLinkUsesCachedGlsl = deferLink;
                return;
            }
            catch (const Renderer::ShaderException&)
            {
                LOG_WARN("[MilkdropShader] Cached transpiled GLSL failed to compile; re-transpiling " + shaderTypeString + " shader");
            }
        }
    }

    // Transpile from HLSL (aka preset shader aka DirectX shader) to GLSL (aka OpenGL shader lang).
    // A background preparation may already have done this with the same inputs: the preprocessed
    // code is the same string and the generator version a process constant, so if the declarations
    // match too, its output is exactly what the transpiler would produce here.
    std::string glslCode;
    std::string errorMessage;
    bool transpiled{false};
    if (prepared && prepared->transpiled && prepared->samplerDeclarations == samplerDeclarations && prepared->texSizeDeclarations == texSizeDeclarations)
    {
        g_preparedGlslUsed++;
        glslCode = std::move(prepared->glsl);
        errorMessage = std::move(prepared->transpileError);
        transpiled = prepared->transpileSucceeded;
#ifdef PROJECTM_WEBGPU
        wgslTexSizeMembers = std::move(prepared->texSizeMembers);
#endif
    }
#ifdef PROJECTM_WEBGPU
    else if (wgsl)
    {
        g_renderThreadTranspiles++;
        transpiled = TranspileToWgsl(program, samplerDeclarations, texSizeDeclarations, glslCode, wgslTexSizeMembers, errorMessage);
    }
#endif
    else
    {
        if (prepared && prepared->transpiled)
        {
            g_preparedGlslMismatched++;

            LOG_DEBUG("[MilkdropShader] Prepared " + shaderTypeString + " shader declarations differ from the render thread's; transpiling again");
        }
        g_renderThreadTranspiles++;
        transpiled = ShaderTranspiler::TranspileToGlsl(program, samplerDeclarations, texSizeDeclarations,
                                                       MilkdropStaticShaders::Get()->GetGlslGeneratorVersion(),
                                                       glslCode, errorMessage);
    }
    if (!transpiled)
    {
        LOG_DEBUG("[MilkdropShader] Failed " + shaderTypeString + " shader code:\n" + program);
        throw Renderer::ShaderException("[MilkdropShader] Error translating HLSL " + shaderTypeString + " shader: " + errorMessage);
    }

    LOG_TRACE("[MilkdropShader] Transpiled GLSL " + shaderTypeString + " shader code:\n" + glslCode);

    if (!cacheKey.empty())
    {
        Renderer::StoreTranspiledGlsl(cacheKey, shaderTypeInt, glslCode);
    }

    // Now we have GLSL source for the preset shader program (hopefully it's valid!)
    // Compile the preset shader fragment shader with the standard vertex shader and cross our fingers.
    compileGlsl(glslCode);
}

void MilkdropShader::UpdateMaxBlurLevel(BlurTexture::BlurLevel requestedLevel, MilkdropShaderSource& source)
{
    if (source.maxBlurLevelRequired >= requestedLevel)
    {
        return;
    }

    source.maxBlurLevelRequired = requestedLevel;

    if (source.maxBlurLevelRequired == BlurTexture::BlurLevel::Blur3)
    {
        source.samplerNames.insert("blur1");
        source.samplerNames.insert("blur2");
        source.samplerNames.insert("blur3");
    }
    else if (source.maxBlurLevelRequired == BlurTexture::BlurLevel::Blur2)
    {
        source.samplerNames.insert("blur1");
        source.samplerNames.insert("blur2");
    }
    else
    {
        source.samplerNames.insert("blur1");
    }
}

} // namespace MilkdropPreset
} // namespace libprojectM
