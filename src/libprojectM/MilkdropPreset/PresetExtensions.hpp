/**
 * @file PresetExtensions.hpp
 * @brief The typed contents of a preset's <tt>[pm_ext]</tt> section (#398, docs/MILK_PRESET_GUIDE.md "The [pm_ext] section").
 *
 * Milkdrop+ presets keep their extensions in a section of their own, so Milkdrop and other players
 * load them without the extensions. This build renders the audio textures; the other blocks are
 * read, checked and clamped, so their keys are fixed and fuzzed, and reported as not rendered yet.
 */
#pragma once

#include "ShaderTranspiler.hpp"

#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

class PresetFileParser;

/**
 * @brief A GPU particle system, <tt>particles_N_*</tt> (#398 phase 2). Read, not rendered yet.
 */
struct ParticleSystemDesc {
    enum class Emitter : int
    {
        Point,  //!< All particles start at the emitter position.
        Ring,   //!< On a circle around it.
        Screen, //!< Anywhere on the screen.
    };
    enum class Blend : int
    {
        Additive,
        Alpha,
    };
    enum class Layer : int
    {
        Feedback, //!< Into the main texture after the warp, like waves and shapes: trails come from the warp.
        Overlay,  //!< Over the composite's output: no trails, the composite shader does not see them.
    };

    int index{};                     //!< N in particles_N_.
    int count{};                     //!< particles_N_count, 1..PresetExtensions::MaxParticleCount.
    Emitter emitter{Emitter::Point}; //!< particles_N_emitter=point|ring|screen.
    float life{2.0f};                //!< particles_N_life, seconds, MinParticleLife..MaxParticleLife.
    Blend blend{Blend::Additive};    //!< particles_N_blend=additive|alpha.
    Layer layer{Layer::Feedback};    //!< particles_N_layer=feedback|overlay.
    std::string texture;             //!< particles_N_texture: a texture name the sprites sample, or empty.
    std::string initCode;            //!< particles_N_init_1.. (equations), run when a particle is born.
    std::string perParticleCode;     //!< particles_N_per_particle_1.. (equations), run every frame per particle.
};

/**
 * @brief A glTF mesh layer, <tt>mesh_N_*</tt> (#398 phase 3). Read, not rendered yet.
 */
struct MeshLayerDesc {
    enum class Material : int
    {
        Flat,   //!< The mesh's own base color.
        Shader, //!< mesh_N_shader_1..: an HLSL pixel shader.
    };

    int index{};                       //!< N in mesh_N_.
    std::string file;                  //!< mesh_N_file: a .glb/.gltf base name in the preset's texture/preset directories.
    std::string perFrameCode;          //!< mesh_N_per_frame_1.. (equations): rx, ry, rz, tx, ty, tz, scale.
    Material material{Material::Flat}; //!< mesh_N_material=flat|shader.
    std::string shader;                //!< mesh_N_shader_1.. (HLSL), when material=shader.
};

/**
 * @brief The full-screen raymarch/SDF pass, <tt>raymarch_*</tt> (#398 phase 4), rendered by RaymarchPass.
 */
struct RaymarchPassDesc {
    enum class Layer : int
    {
        Warp,      //!< Blended into the image before the warp: it feeds back.
        Composite, //!< Blended into the image the composite reads: this frame only.
    };

    std::string shader;       //!< raymarch_shader_1.. (HLSL).
    Layer layer{Layer::Warp}; //!< raymarch_layer=warp|composite.
    int steps{64};            //!< raymarch_steps, 1..PresetExtensions::MaxRaymarchSteps: the compile-time loop bound.
};

/**
 * @brief The <tt>[pm_ext]</tt> section of a preset, read into typed blocks.
 *
 * Reading never fails: an unknown key or block, a value out of range or a version this build
 * does not know becomes an entry in warnings, and the preset loads without that part.
 */
class PresetExtensions
{
public:
    static constexpr int SupportedVersion{1}; //!< The pm_ext_version this build reads.

    static constexpr int MaxParticleSystems{4};         //!< particles_0_ .. particles_3_.
    static constexpr int MaxParticleCount{1 << 20};     //!< Parse-time cap; a particle renderer may cap lower.
    static constexpr float MinParticleLife{0.01f};      //!< Seconds.
    static constexpr float MaxParticleLife{60.0f};      //!< Seconds.
    static constexpr int MaxMeshLayers{4};              //!< mesh_0_ .. mesh_3_.
    static constexpr size_t MaxMeshFileNameLength{128}; //!< Characters in mesh_N_file.
    static constexpr int MaxFeedbackBuffers{4};         //!< feedback_count, Milkdrop's own buffer included.
    static constexpr int MaxRaymarchSteps{256};         //!< raymarch_steps upper bound.
    static constexpr size_t MaxTextureNameLength{64};   //!< Characters in particles_N_texture, as for live textures.
    static constexpr size_t MaxWarnings{32};            //!< Warnings kept; the rest are counted in one last line.

    /**
     * @brief Reads the preset's [pm_ext] section.
     * @param parsedFile The preset file.
     * @return The extensions; version 0 and nothing enabled if the preset has no usable section.
     */
    static auto Read(const PresetFileParser& parsedFile) -> PresetExtensions;

    /**
     * @brief Whether any extension is enabled.
     */
    [[nodiscard]] auto Any() const -> bool;

    /**
     * @brief What the extensions change about the preset's shaders.
     */
    [[nodiscard]] auto ShaderOptions() const -> ShaderTranspiler::ShaderOptions;

    /**
     * @brief The blocks this build reads but does not render yet, e.g. "particles_0", "raymarch".
     *
     * A preset that uses them renders without them (on Milkdrop too); the load log says so.
     */
    [[nodiscard]] auto UnrenderedBlocks() const -> std::vector<std::string>;

    int version{0};                            //!< pm_ext_version as declared; 0: no usable [pm_ext] section.
    bool audioTextures{false};                 //!< audio_tex=1: sampler_pm_fft, sampler_pm_wave, sampler_pm_history.
    int feedbackCount{1};                      //!< feedback_count, 1..MaxFeedbackBuffers (FeedbackBuffers).
    std::vector<ParticleSystemDesc> particles; //!< By index, each at most once.
    std::vector<MeshLayerDesc> meshes;         //!< By index, each at most once.
    std::optional<RaymarchPassDesc> raymarch;  //!< The raymarch pass, if the preset has one.
    std::vector<std::string> warnings;         //!< What was ignored or clamped, for the load log. At most MaxWarnings + 1.

private:
    void Warn(std::string message);

    size_t m_droppedWarnings{0}; //!< Warnings past MaxWarnings.
};

} // namespace MilkdropPreset
} // namespace libprojectM
