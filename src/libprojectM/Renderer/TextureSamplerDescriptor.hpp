#pragma once

#include "Renderer/Sampler.hpp"
#include "Renderer/Shader.hpp"
#include "Renderer/Texture.hpp"

#include <glm/vec4.hpp>

#include <memory>
#include <optional>

namespace libprojectM {
namespace Renderer {

class TextureManager;

/**
 * @brief A pair of a texture and a sampler for use in shaders.
 *
 * This class uses weak pointers to store the information. This allows implementations to
 * store the descriptor while allowing to check if it's necessary to retrieve a new one from
 * the texture manager, for example if the texture search paths were changed, a texture has
 * been purged or the manager has been cleaned/recreated.
 *
 * For this to work properly, it's recommended to only store the descriptor, and not a shared
 * pointer to any of the stored resources.
 */
class TextureSamplerDescriptor
{
public:
    TextureSamplerDescriptor() = default;

    /**
     * @brief Constructor. Creates a new descriptor for a texture and an associated sampler.
     * @param texture A pointer to a texture.
     * @param sampler A pointer to a sampler.
     * @param samplerName The name of the original sampler, e.g. "mytex_pw".
     * @param sizeName The name of the texsize uniform, e.g. "mytex".
     */
    TextureSamplerDescriptor(const std::shared_ptr<class Texture>& texture,
                             const std::shared_ptr<class Sampler>& sampler,
                             std::string samplerName,
                             std::string sizeName);

    TextureSamplerDescriptor(const TextureSamplerDescriptor& other) = default;
    TextureSamplerDescriptor(TextureSamplerDescriptor&& other) = default;
    auto operator=(const TextureSamplerDescriptor& other) -> TextureSamplerDescriptor& = default;
    auto operator=(TextureSamplerDescriptor&& other) -> TextureSamplerDescriptor& = default;

    /**
     * @brief Returns if the descriptor contains a valid texture and sampler.
     * @return true if both texture and sampler are valid, false if at least one is invalid or nullptr.
     */
    auto Empty() const -> bool;

    /**
     * @brief The bind group entry for this texture and sampler on @a unit, or nothing without both.
     */
    [[nodiscard]] auto Binding(int unit) const -> std::optional<Device::TextureBinding>;

    /**
     * @brief The sampler's uniform name in the GLSL ("sampler_" + its name).
     */
    [[nodiscard]] auto SamplerUniform() const -> const std::string&
    {
        return m_samplerUniform;
    }

    /**
     * @brief The short sampler name SamplerDeclaration() also declares for a prefixed random
     *        texture ("sampler_rand00" for "rand00_smalltiled"), else empty.
     *
     * Milkdrop never bound it, so it reads texture unit 0 (BindGroupLayoutDesc entries map it there).
     */
    [[nodiscard]] auto ShortSamplerUniform() const -> const std::string&
    {
        return m_shortSamplerUniform;
    }

    /**
     * @brief The texsize uniform's name ("texsize_" + its size name), a member of the shader's
     *        texsize block (Renderer::TexSizeUniforms).
     */
    [[nodiscard]] auto SizeUniform() const -> const std::string&
    {
        return m_sizeUniform;
    }

    /**
     * @brief The short texsize name of a prefixed random texture ("texsize_rand00" for
     *        "rand00_smalltiled"), else empty. It has the same value as SizeUniform().
     */
    [[nodiscard]] auto ShortSizeUniform() const -> const std::string&
    {
        return m_shortSizeUniform;
    }

    /**
     * @brief The texsize value: width, height, 1/width, 1/height; nothing without a texture
     *        and sampler.
     */
    [[nodiscard]] auto TextureSize() const -> std::optional<glm::vec4>;

    /**
     * @brief Returns a pointer to the stored texture.
     * @return A shared pointer to the stored texture, or nullptr if the texture is invalid or empty.
     */
    auto Texture() const -> std::shared_ptr<class Texture>;

    /**
     * @brief Updates the internal texture with a new one.
     * @param texture A shared pointer to the new texture.
     */
    void Texture(const std::shared_ptr<class Texture>& texture);

    /**
     * @brief Updates the internal texture with a new one.
     * @param texture A weak pointer to the new texture.
     */
    void Texture(const std::weak_ptr<class Texture>& texture);

    /**
     * @brief Returns a pointer to the stored sampler.
     * @return A shared pointer to the stored sampler, or nullptr if the sampler is invalid or empty.
     */
    auto Sampler() const -> std::shared_ptr<class Sampler>;

    /**
     * @brief Returns the shader sampler HLSL declaration.
     * @return The sampler declaration for use in the preset HLSL shaders.
     */
    auto SamplerDeclaration() const -> std::string;

    /**
     * @brief Returns the shader texsize HLSL declaration.
     * @return The texsize declaration for use in the preset HLSL shaders.
     */
    auto TexSizeDeclaration() const -> std::string;

    /**
     * @brief The sampler declaration a non-empty descriptor with this name would produce.
     *
     * SamplerDeclaration() is built from this, so code that has to predict a
     * shader's declarations without a texture or render context (background preset
     * preparation) produces byte-identical text.
     * @param samplerName The sampler name, without the "sampler_" prefix.
     * @param volumeTexture True if the texture is a 3D texture.
     * @return The sampler declaration.
     */
    static auto SamplerDeclarationFor(const std::string& samplerName, bool volumeTexture) -> std::string;

    /**
     * @brief The texsize declaration a non-empty descriptor with this size name would produce.
     * @param sizeName The size name, without the "texsize_" prefix. May be empty.
     * @return The texsize declaration, or an empty string if sizeName is empty.
     */
    static auto TexSizeDeclarationFor(const std::string& sizeName) -> std::string;

    /**
     * @brief Tries to update the texture and sampler from the given texture manager if invalid.
     * @param textureManager The texture manager to retrieve the new data from.
     */
    void TryUpdate(TextureManager& textureManager);

private:
    std::shared_ptr<class Texture> m_texture; //!< A reference to the texture.
    std::shared_ptr<class Sampler> m_sampler; //!< A reference to the sampler.
    std::string m_samplerName; //!< The name of the texture sampler as referenced in the shader.
    std::string m_sizeName; //!< The name of the "texsize_" uniform as referenced in the shader.

    // The uniform names, built once here: the bind groups that look them up must not build strings.
    std::string m_samplerUniform;       //!< "sampler_" + m_samplerName.
    std::string m_sizeUniform;          //!< "texsize_" + m_sizeName.
    std::string m_shortSizeUniform;     //!< "texsize_randNN" for a prefixed random texture, else empty.
    std::string m_shortSamplerUniform;  //!< "sampler_randNN" for a prefixed random texture, else empty.
    bool m_updateFailed{false}; //!< Set to true if the update try failed, e.g. texture could not be loaded.
};

} // namespace Renderer
} // namespace libprojectM
