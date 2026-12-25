#pragma once

#include "Renderer/TextureSamplerDescriptor.hpp"
#include "Renderer/TextureTypes.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace libprojectM {
namespace Renderer {

class TextureManager
{
public:
    TextureManager() = delete;

    /**
     * Constructor.
     * @param textureSearchPaths List of paths to search for textures. These paths are searched in the given order.
     */
    TextureManager(const std::vector<std::string>& textureSearchPaths);

    ~TextureManager() = default;

    /**
     * @brief Loads a texture and returns a descriptor with the given name.
     * Resets the texture age to zero.
     * @param fullName
     * @return
     */
    auto GetTexture(const std::string& fullName) -> TextureSamplerDescriptor;

    /**
     * @brief Like GetTexture(), for a texture that is optional: no placeholder and no warning if it is missing.
     * @param fullName The sampler name, with an optional filter/wrap prefix, e.g. "fc_pm_wipe_mask".
     * @return The descriptor (a live texture, a texture from the load callback or from a file),
     *         or nullopt if there is no texture of that name.
     */
    auto FindTexture(const std::string& fullName) -> std::optional<TextureSamplerDescriptor>;

    /**
     * @brief Looks for a file that is not a texture (a mesh) in the texture search paths.
     * @param fileName File name with extension, without a directory. Case-insensitive.
     * @return The path of the first match, in the order of the search paths, or nullopt.
     */
    auto FindFile(const std::string& fileName) const -> std::optional<std::string>;

    /**
     * @brief Returns a random texture descriptor, optionally using a prefix (after the `randXX_` name).
     * Will use the default texture loading logic by calling GetTexture() if a texture was selected.
     * @param randomName The filename prefix to filter. If empty, all available textures are matches. Case-insensitive.
     * @return A texture descriptor with the random texture and a default sampler, or an empty sampler if no texture could be matched.
     */
    auto GetRandomTexture(const std::string& randomName) -> TextureSamplerDescriptor;

    /**
     * @brief Returns a sampler for the given name.
     * Does not load any texture, only analyzes the prefix.
     * @param fullName The name of the sampler as used in the preset.
     * @return A sampler with the prefixed mode, or the default settings.
     */
    auto GetSampler(const std::string& fullName) -> std::shared_ptr<class Sampler>;

    /**
     * @brief Purges unused textures and increments the age counter of all stored textures.
     * Also resets the scanned texture list. Must be called exactly once per preset load.
     */
    void PurgeTextures();

    /**
     * @brief Re-reads a texture loaded from a file and updates it in place.
     *
     * The texture search paths are rescanned first, so a file written since the last preset
     * load is found. Every preset already sampling the texture sees the new image on its next
     * frame, without being reloaded.
     *
     * @param name The texture's file base name, without extension or filter/wrap prefix, e.g. "pm_depth_map".
     * @return true if a texture of that name was loaded from a file and has been updated;
     *         false if none was (it is then loaded on the next preset load that asks for it,
     *         and a running preset keeps whatever it got), the file is gone or can't be decoded.
     */
    auto ReloadTexture(const std::string& name) -> bool;

    /**
     * @brief Creates a texture the host feeds with frames (a camera, a video), or resizes one.
     *
     * A live texture is found by name like a texture file (`sampler_webcam` for "webcam") and wins
     * over a file or the load callback of that name. It is never purged and keeps its device
     * texture for its whole life: resizing it here or rewriting it with UpdateLiveTexture() shows in
     * every preset already sampling it on its next frame. A preset that sampled the name before it
     * was registered keeps what it got then (the black placeholder) until it is reloaded.
     *
     * A new texture starts black. Registering a live texture again at the same size keeps its
     * image; at another size the image is cleared to black, in place.
     *
     * @param name Base name, 1-64 ASCII letters, digits and underscores. Case-insensitive.
     *             "main", "blur1".."blur3", "randNN" (two digits, any suffix) and the generated textures (noise_*,
     *             noisevol_*, idlem, idleheadphones) are refused, as is a name a texture from the
     *             load callback holds.
     * @param width Width in pixels, 1..MaxLiveTextureSize.
     * @param height Height in pixels, 1..MaxLiveTextureSize.
     * @return true if the texture exists at that size now.
     */
    auto RegisterLiveTexture(const std::string& name, int width, int height) -> bool;

    /**
     * @brief Uploads a new frame into a live texture, without re-allocating it.
     * @param name The name it was registered with (any case).
     * @param rgba width * height RGBA8 pixels, top row first.
     * @param bytes Size of @a rgba; must be exactly width * height * 4.
     * @return true if the frame was uploaded; false for an unknown name or a size mismatch.
     */
    auto UpdateLiveTexture(const std::string& name, const void* rgba, size_t bytes) -> bool;

    /**
     * @brief Removes a live texture. Presets sampling it keep its last frame until reloaded.
     * @return true if a live texture of that name existed.
     */
    auto UnregisterLiveTexture(const std::string& name) -> bool;

    /**
     * @brief The live textures by lower-case name, to carry them over to a new texture manager.
     */
    auto LiveTextures() const -> const std::map<std::string, std::shared_ptr<Texture>>&;

    /**
     * @brief Takes over live textures from the manager this one replaces (new texture paths).
     * The same texture objects, so presets sampling them are unaffected.
     */
    void AdoptLiveTextures(const std::map<std::string, std::shared_ptr<Texture>>& liveTextures);

    /**
     * @brief Whether @a name may name a live texture, by its form alone (see RegisterLiveTexture()).
     */
    static auto IsValidLiveTextureName(const std::string& name) -> bool;

    static constexpr int MaxLiveTextureSize{8192}; //!< Largest width or height of a live texture.

    /**
     * @brief Sets a callback function for loading textures from non-filesystem sources.
     * @param callback The callback function, or nullptr to disable.
     */
    void SetTextureLoadCallback(TextureLoadCallback callback);

    /**
     * @brief Lower-case base names of the texture files found in the search paths.
     *
     * The same list GetRandomTexture() picks from. Scans the search paths if they were not scanned
     * since the last PurgeTextures(). Used to snapshot texture state for background preset preparation.
     * @return The base names, in scan order.
     */
    auto ScannedTextureFileNames() -> std::vector<std::string>;

    /**
     * @brief Names of the currently known textures that are volume (3D) textures.
     *
     * GetTexture() returns a stored texture with its own type; every texture it has to load is 2D.
     * @return The texture names, as GetTexture() looks them up.
     */
    auto VolumeTextureNames() const -> std::set<std::string>;

    /**
     * @brief The texture name GetTexture() looks up for a qualified sampler name, i.e. without the wrap/filter prefix.
     * @param qualifiedName The sampler name as used in the preset, e.g. "fw_clouds".
     * @return The unqualified texture name, e.g. "clouds".
     */
    static auto UnqualifiedTextureName(const std::string& qualifiedName) -> std::string;

private:
    /**
     * Texture usage statistics. Used to determine when to purge a texture.
     */
    struct UsageStats {
        UsageStats(uint64_t size)
            : sizeBytes(size){};

        uint32_t age{};       //!< Age of the texture. Represents the number of presets loaded since it was last retrieved.
        uint64_t sizeBytes{}; //!< The texture in-memory size in bytes.
    };

    /**
     * @brief Bytes of an RGBA8 image, computed in 64 bits: the dimensions come from user image
     *        files, and width * height * 4 in int or uint32_t overflows from 32768x32768 up.
     * @return 0 for a non-positive dimension.
     */
    static auto RgbaImageBytes(int width, int height) -> uint64_t;

    /**
     * A scanned texture file on the disk.
     */
    struct ScannedFile {
        std::string filePath;          //!< Full path to the texture file
        std::string lowerCaseBaseName; //!< Texture base file name, lower case.
    };

    auto TryLoadingTexture(const std::string& name, bool warnIfMissing = true) -> TextureSamplerDescriptor;

    void Preload();

    auto LoadTexture(const ScannedFile& file) -> std::shared_ptr<Texture>;

    void AddTextureFile(const std::string& fileName, const std::string& baseName);

    static void ExtractTextureSettings(std::string_view qualifiedName, Device::WrapMode& wrapMode, Device::FilterMode& filterMode, std::string& name);

    void ScanTextures();

    /**
     * @brief The unsized 8-bit format for an image with 1-4 channels, or nothing for any other count.
     */
    static auto TextureFormatFromChannels(int channels) -> std::optional<Device::TextureFormat>;

    std::vector<std::string> m_textureSearchPaths;  //!< Search paths to scan for textures.
    std::string m_currentPresetDir;                 //!< Path of the current preset to add to the search list.
    std::vector<ScannedFile> m_scannedTextureFiles; //!< The cached list with scanned texture files.
    bool m_filesScanned{false};                     //!< true if files were scanned since last preset load.

    std::shared_ptr<Texture> m_placeholderTexture;                          //!< Texture used if a requested file couldn't be found. A black 1x1 texture.
    std::map<std::string, std::shared_ptr<Texture>> m_textures;             //!< All loaded textures, including generated ones.
    std::set<std::string> m_fileTextures;                                   //!< Names in m_textures that LoadTexture() read from a file.
    std::map<std::string, std::shared_ptr<Texture>> m_liveTextures;         //!< Host-fed textures by lower-case name, also in m_textures.
    std::map<std::pair<Device::WrapMode, Device::FilterMode>, std::shared_ptr<Sampler>> m_samplers; //!< The four sampler objects for each combination of wrap and filter modes.
    std::map<std::string, UsageStats> m_textureStats;                       //!< Map with texture stats for user-loaded files.
    std::vector<std::string> m_randomTextures;
    std::vector<std::string> m_extensions{".jpg", ".jpeg", ".dds", ".png", ".tga", ".bmp", ".dib"};

    TextureLoadCallback m_textureLoadCallback; //!< Optional callback for loading textures from non-filesystem sources.
};

} // namespace Renderer
} // namespace libprojectM
