#include "Renderer/TextureManager.hpp"

#include "Renderer/FileScanner.hpp"
#include "Renderer/IdleTextures.hpp"
#include "Renderer/MilkdropNoise.hpp"
#include "Renderer/Texture.hpp"

#include <Logging.hpp>
#include <RandomSeed.hpp>
#include <Utils.hpp>

#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

namespace libprojectM {
namespace Renderer {

TextureManager::TextureManager(const std::vector<std::string>& textureSearchPaths)
    : m_textureSearchPaths(textureSearchPaths)
    , m_placeholderTexture(std::make_shared<Texture>("placeholder", 1, 1, false))
{
    Preload();
}

TextureSamplerDescriptor TextureManager::GetTexture(const std::string& fullName)
{
    std::string unqualifiedName;
    Device::WrapMode wrapMode{};
    Device::FilterMode filterMode{};

    ExtractTextureSettings(fullName, wrapMode, filterMode, unqualifiedName);
    if (m_textures.find(unqualifiedName) == m_textures.end())
    {
        return TryLoadingTexture(fullName);
    }

    return {m_textures[unqualifiedName], m_samplers.at({wrapMode, filterMode}), fullName, unqualifiedName};
}

auto TextureManager::FindFile(const std::string& fileName) const -> std::optional<std::string>
{
    const auto dot = fileName.rfind('.');
    if (dot == std::string::npos)
    {
        return std::nullopt;
    }
    const auto lowerCaseBaseName = Utils::ToLower(fileName.substr(0, dot));
    std::vector<std::string> extensions{fileName.substr(dot)};
    std::optional<std::string> found;
    FileScanner(m_textureSearchPaths, extensions).Scan([&](const std::string& path, const std::string& baseName) {
        if (!found && Utils::ToLower(baseName) == lowerCaseBaseName)
        {
            found = path;
        }
    });
    return found;
}

auto TextureManager::FindTexture(const std::string& fullName) -> std::optional<TextureSamplerDescriptor>
{
    std::string unqualifiedName;
    Device::WrapMode wrapMode{};
    Device::FilterMode filterMode{};

    ExtractTextureSettings(fullName, wrapMode, filterMode, unqualifiedName);
    if (m_textures.find(unqualifiedName) != m_textures.end())
    {
        return TextureSamplerDescriptor{m_textures[unqualifiedName], m_samplers.at({wrapMode, filterMode}), fullName, unqualifiedName};
    }

    auto descriptor = TryLoadingTexture(fullName, false);
    if (descriptor.Texture() == m_placeholderTexture)
    {
        return std::nullopt;
    }
    return descriptor;
}

auto TextureManager::GetSampler(const std::string& fullName) -> std::shared_ptr<class Sampler>
{
    std::string unqualifiedName;
    Device::WrapMode wrapMode{};
    Device::FilterMode filterMode{};

    ExtractTextureSettings(fullName, wrapMode, filterMode, unqualifiedName);

    return m_samplers.at({wrapMode, filterMode});
}

void TextureManager::Preload()
{
    // Create samplers
    using Device::FilterMode;
    using Device::WrapMode;
    for (const auto& [wrapMode, filterMode] : {std::make_pair(WrapMode::ClampToEdge, FilterMode::Linear),
                                               std::make_pair(WrapMode::ClampToEdge, FilterMode::Nearest),
                                               std::make_pair(WrapMode::Repeat, FilterMode::Linear),
                                               std::make_pair(WrapMode::Repeat, FilterMode::Nearest)})
    {
        m_samplers.emplace(std::make_pair(wrapMode, filterMode), std::make_shared<Sampler>(wrapMode, filterMode));
    }

    int width{};
    int height{};
    int channels{};

    {
        std::unique_ptr<stbi_uc, decltype(&free)> const imageData(stbi_load_from_memory(M_data, M_bytes, &width, &height, &channels, 0), free);

        auto format = TextureFormatFromChannels(channels);
        if (imageData.get() != nullptr && format)
        {
            m_textures["idlem"] = std::make_shared<Texture>("idlem", reinterpret_cast<const void*>(imageData.get()), Device::TextureTarget::Texture2D, width, height, 0, *format, false);
        }
    }

    {
        std::unique_ptr<stbi_uc, decltype(&free)> const imageData(stbi_load_from_memory(headphones_data, headphones_bytes, &width, &height, &channels, 0), free);

        auto format = TextureFormatFromChannels(channels);
        if (imageData.get() != nullptr && format)
        {
            m_textures["idleheadphones"] = std::make_shared<Texture>("idleheadphones", reinterpret_cast<const void*>(imageData.get()), Device::TextureTarget::Texture2D, width, height, 0, *format, false);
        }
    }

    // Noise textures
    m_textures["noise_lq_lite"] = MilkdropNoise::LowQualityLite();
    m_textures["noise_lq"] = MilkdropNoise::LowQuality();
    m_textures["noise_mq"] = MilkdropNoise::MediumQuality();
    m_textures["noise_hq"] = MilkdropNoise::HighQuality();
    m_textures["noisevol_lq"] = MilkdropNoise::LowQualityVolume();
    m_textures["noisevol_hq"] = MilkdropNoise::HighQualityVolume();
}

void TextureManager::PurgeTextures()
{
    // Increment age of all textures
    for (auto& texture : m_textures)
    {
        if (texture.second->IsUserTexture())
        {
            m_textureStats.at(texture.first).age++;
        }
    }

    // Clear file cache
    m_scannedTextureFiles.clear();
    m_filesScanned = false;

    // Only purge textures with an age of 2 or higher, so we don't evict textures used by the preset being blended out
    uint32_t newest = 99999999;
    uint32_t oldest = 0;
    bool foundTextureToEvict = false;
    for (const auto& stat : m_textureStats)
    {
        if (stat.second.sizeBytes > 0 && stat.second.age > 1)
        {
            newest = std::min(newest, stat.second.age);
            oldest = std::max(oldest, stat.second.age);
            foundTextureToEvict = true;
        }
    }

    if (!foundTextureToEvict)
    {
        return;
    }

    double biggestBytes = 0.0;
    std::string biggestName;
    for (const auto& stat : m_textureStats)
    {
        if (stat.second.sizeBytes > 0 && stat.second.age > 1)
        {
            // All candidates the same age makes this 0/0; weigh them equally instead of casting NaN.
            auto sizeMultiplicator = oldest > newest ? 1.0f + static_cast<float>(stat.second.age - newest) / static_cast<float>(oldest - newest) : 1.0f;
            auto scaledSize = static_cast<uint32_t>(stat.second.sizeBytes * sizeMultiplicator);
            if (scaledSize > biggestBytes)
            {
                biggestBytes = scaledSize;
                biggestName = stat.first;
            }
        }
    }

    if (biggestName.empty())
    {
        return;
    }

    // Purge one texture. No need to inform presets, as the texture will stay alive until the preset
    // is unloaded.
    m_textures.erase(m_textures.find(biggestName));
    m_textureStats.erase(m_textureStats.find(biggestName));
    m_fileTextures.erase(biggestName);

    LOG_DEBUG("[TextureManager] Purged texture \"" + biggestName + "\"");
}

auto TextureManager::ReloadTexture(const std::string& name) -> bool
{
    // A file base name, not a sampler name: "pm_depth_map" must not lose "pm_" as a filter prefix.
    std::string const lowerCaseName = Utils::ToLower(name);

    auto const loaded = m_textures.find(lowerCaseName);
    if (loaded == m_textures.end() || m_fileTextures.count(lowerCaseName) == 0)
    {
        // Not loaded, or not from a file (generated, or from the load callback): nothing a
        // file can update in place.
        return false;
    }

    // The file may have been written since the last scan.
    m_scannedTextureFiles.clear();
    m_filesScanned = false;
    ScanTextures();

    for (const auto& file : m_scannedTextureFiles)
    {
        if (file.lowerCaseBaseName != lowerCaseName)
        {
            continue;
        }

        int width{};
        int height{};
        std::unique_ptr<stbi_uc, decltype(&free)> imageData(stbi_load(file.filePath.c_str(), &width, &height, nullptr, 4), free);
        if (imageData == nullptr || width <= 0 || height <= 0)
        {
            LOG_WARN("[TextureManager] Failed to decode \"" + file.filePath + "\" for reloading texture \"" + name + "\"");
            return false;
        }

        loaded->second->Replace(imageData.get(), width, height);
        auto stats = m_textureStats.find(lowerCaseName);
        if (stats != m_textureStats.end())
        {
            stats->second.sizeBytes = RgbaImageBytes(width, height);
        }
        LOG_DEBUG("[TextureManager] Reloaded texture \"" + name + "\" from file: " + file.filePath);
        return true;
    }

    return false;
}

auto TextureManager::IsValidLiveTextureName(const std::string& name) -> bool
{
    constexpr size_t maxNameLength = 64;
    if (name.empty() || name.length() > maxNameLength)
    {
        return false;
    }
    if (!std::all_of(name.begin(), name.end(), [](char character) {
            return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '_';
        }))
    {
        return false;
    }

    // Names the shader resolves itself (MilkdropShader::LoadTexturesAndCompile()) never reach
    // GetTexture(), so a live texture of that name could not be sampled.
    std::string const lowerCaseName = Utils::ToLower(name);
    if (lowerCaseName == "main" || lowerCaseName == "blur1" || lowerCaseName == "blur2" || lowerCaseName == "blur3")
    {
        return false;
    }
    // "randNN[_prefix]" picks a random texture file (MilkdropShader's IsRandomTextureName()).
    auto const isDigit = [](char character) { return character >= '0' && character <= '9'; };
    return !(lowerCaseName.length() >= 6 && lowerCaseName.compare(0, 4, "rand") == 0 && isDigit(lowerCaseName.at(4)) && isDigit(lowerCaseName.at(5)));
}

auto TextureManager::RegisterLiveTexture(const std::string& name, int width, int height) -> bool
{
    if (!IsValidLiveTextureName(name) || width <= 0 || height <= 0 || width > MaxLiveTextureSize || height > MaxLiveTextureSize)
    {
        return false;
    }

    std::string const lowerCaseName = Utils::ToLower(name);
    std::vector<uint8_t> const black(static_cast<size_t>(RgbaImageBytes(width, height)), 0);

    auto const live = m_liveTextures.find(lowerCaseName);
    if (live != m_liveTextures.end())
    {
        if (live->second->Width() != width || live->second->Height() != height)
        {
            // Same device texture, new storage: everything bound to it follows.
            live->second->Replace(black.data(), width, height);
        }
        return true;
    }

    auto const existing = m_textures.find(lowerCaseName);
    if (existing != m_textures.end() && m_fileTextures.count(lowerCaseName) == 0)
    {
        // Generated (noise, idle images) or the host's own through the load callback.
        LOG_WARN("[TextureManager] Cannot register live texture \"" + name + "\": a built-in or callback texture has that name");
        return false;
    }

    // Not purge-tracked (isUserTexture false): the host decides when it goes.
    auto texture = std::make_shared<Texture>(lowerCaseName, black.data(), Device::TextureTarget::Texture2D, width, height, 0, Device::TextureFormat::RGBA, false);
    if (texture->Empty())
    {
        return false;
    }

    // A file texture of the same name stays with the presets already sampling it.
    m_fileTextures.erase(lowerCaseName);
    m_textureStats.erase(lowerCaseName);
    m_textures[lowerCaseName] = texture;
    m_liveTextures[lowerCaseName] = std::move(texture);
    LOG_DEBUG("[TextureManager] Registered live texture \"" + lowerCaseName + "\" (" + std::to_string(width) + "x" + std::to_string(height) + ")");
    return true;
}

auto TextureManager::UpdateLiveTexture(const std::string& name, const void* rgba, size_t bytes) -> bool
{
    if (rgba == nullptr)
    {
        return false;
    }
    auto const live = m_liveTextures.find(Utils::ToLower(name));
    if (live == m_liveTextures.end())
    {
        return false;
    }
    const auto& texture = live->second;
    if (static_cast<uint64_t>(bytes) != RgbaImageBytes(texture->Width(), texture->Height()))
    {
        return false;
    }
    texture->Write(rgba);
    return true;
}

auto TextureManager::UnregisterLiveTexture(const std::string& name) -> bool
{
    std::string const lowerCaseName = Utils::ToLower(name);
    if (m_liveTextures.erase(lowerCaseName) == 0)
    {
        return false;
    }
    m_textures.erase(lowerCaseName);
    return true;
}

auto TextureManager::LiveTextures() const -> const std::map<std::string, std::shared_ptr<Texture>>&
{
    return m_liveTextures;
}

void TextureManager::AdoptLiveTextures(const std::map<std::string, std::shared_ptr<Texture>>& liveTextures)
{
    for (const auto& [name, texture] : liveTextures)
    {
        m_fileTextures.erase(name);
        m_textureStats.erase(name);
        m_textures[name] = texture;
        m_liveTextures[name] = texture;
    }
}

auto TextureManager::RgbaImageBytes(int width, int height) -> uint64_t
{
    if (width <= 0 || height <= 0)
    {
        return 0;
    }
    // At most (2^31 - 1)^2 * 4 < 2^64: cannot overflow.
    return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4u;
}

auto TextureManager::TryLoadingTexture(const std::string& name, bool warnIfMissing) -> TextureSamplerDescriptor
{
    Device::WrapMode wrapMode{};
    Device::FilterMode filterMode{};
    std::string unqualifiedName;

    ExtractTextureSettings(name, wrapMode, filterMode, unqualifiedName);

    std::string lowerCaseUnqualifiedName = Utils::ToLower(unqualifiedName);

    // A live texture wins over the callback and files. GetTexture() only found it already if the
    // preset spelled the name in lower case.
    auto const live = m_liveTextures.find(lowerCaseUnqualifiedName);
    if (live != m_liveTextures.end())
    {
        return {live->second, m_samplers.at({wrapMode, filterMode}), name, unqualifiedName};
    }

    // Try callback first if registered
    if (m_textureLoadCallback)
    {
        TextureLoadData loadData;
        m_textureLoadCallback(unqualifiedName, loadData);

        // Check if callback provided an existing texture ID (a GL texture name on the GL device)
        if (loadData.textureId != 0 && loadData.width > 0 && loadData.height > 0)
        {
            // App-provided textures are not owned by projectM - pass false for ownership
            auto newTexture = std::make_shared<Texture>(unqualifiedName, Device::TextureHandle{loadData.textureId},
                                                        Device::TextureTarget::Texture2D, loadData.width, loadData.height, true, false);
            m_textures[lowerCaseUnqualifiedName] = newTexture;
            m_fileTextures.erase(lowerCaseUnqualifiedName);
            uint32_t memoryBytes = loadData.width * loadData.height * (loadData.channels > 0 ? loadData.channels : 4);
            m_textureStats.insert({lowerCaseUnqualifiedName, {memoryBytes}});
            LOG_DEBUG("[TextureManager] Loaded texture \"" + unqualifiedName + "\" from callback (texture ID)");
            return {newTexture, m_samplers.at({wrapMode, filterMode}), name, unqualifiedName};
        }
        else if (loadData.textureId != 0)
        {
            LOG_WARN("[TextureManager] Callback provided texture ID for \"" + unqualifiedName + "\" but width/height are invalid; falling back to filesystem");
        }

        // Check if callback provided raw pixel data
        if (loadData.data != nullptr && loadData.width > 0 && loadData.height > 0)
        {
            int width = static_cast<int>(loadData.width);
            int height = static_cast<int>(loadData.height);
            int channels = static_cast<int>(loadData.channels > 0 ? loadData.channels : 4);

            auto format = TextureFormatFromChannels(channels);
            auto newTexture = format ? std::make_shared<Texture>(unqualifiedName,
                                                                 reinterpret_cast<const void*>(loadData.data),
                                                                 Device::TextureTarget::Texture2D, width, height, 0,
                                                                 *format, true)
                                     : nullptr;
            if (newTexture && !newTexture->Empty())
            {
                m_textures[lowerCaseUnqualifiedName] = newTexture;
                m_fileTextures.erase(lowerCaseUnqualifiedName);
                uint32_t memoryBytes = width * height * channels;
                m_textureStats.insert({lowerCaseUnqualifiedName, {memoryBytes}});
                LOG_DEBUG("[TextureManager] Loaded texture \"" + unqualifiedName + "\" from callback (pixel data)");
                return {newTexture, m_samplers.at({wrapMode, filterMode}), name, unqualifiedName};
            }
            else
            {
                LOG_WARN("[TextureManager] Failed to create a texture from callback pixel data for \"" + unqualifiedName + "\"; falling back to filesystem");
            }
        }
    }

    // Fall back to filesystem loading
    ScanTextures();

    for (const auto& file : m_scannedTextureFiles)
    {
        if (file.lowerCaseBaseName != lowerCaseUnqualifiedName)
        {
            continue;
        }

        auto texture = LoadTexture(file);

        if (texture)
        {
            LOG_DEBUG("[TextureManager] Loaded texture \"" + unqualifiedName + "\" from file: " + file.filePath);
            return {texture, m_samplers.at({wrapMode, filterMode}), name, unqualifiedName};
        }
    }

    if (warnIfMissing)
    {
        LOG_WARN("[TextureManager] Failed to find requested texture \"" + unqualifiedName + "\"");
    }

    // Return a placeholder.
    return {m_placeholderTexture, m_samplers.at({wrapMode, filterMode}), name, unqualifiedName};
}

auto TextureManager::LoadTexture(const ScannedFile& file) -> std::shared_ptr<Texture>
{
    if (m_textures.find(file.lowerCaseBaseName) != m_textures.end())
    {
        return m_textures.at(file.lowerCaseBaseName);
    }

    int width{};
    int height{};

    std::unique_ptr<stbi_uc, decltype(&free)> imageData(stbi_load(file.filePath.c_str(), &width, &height, nullptr, 4), free);

    if (imageData.get() == nullptr)
    {
        LOG_DEBUG("[TextureManager] Failed to decode image data.");
        return {};
    }

    auto newTexture = std::make_shared<Texture>(file.lowerCaseBaseName, reinterpret_cast<const void*>(imageData.get()), Device::TextureTarget::Texture2D, width, height, 0, Device::TextureFormat::RGBA, true);

    imageData.reset();

    uint64_t const memoryBytes = RgbaImageBytes(width, height); // RGBA, unsigned byte color channels.
    m_textures[file.lowerCaseBaseName] = newTexture;
    m_textureStats.insert({file.lowerCaseBaseName, {memoryBytes}});
    m_fileTextures.insert(file.lowerCaseBaseName);

    return newTexture;
}

auto TextureManager::GetRandomTexture(const std::string& randomName) -> TextureSamplerDescriptor
{
    std::string selectedFilename;

    // From the engine's random stream, so a deterministic seed pins the pick too.
    std::default_random_engine rndEngine(RandomSeed::Next());

    ScanTextures();

    std::string lowerCaseName = Utils::ToLower(randomName);

    if (m_scannedTextureFiles.empty())
    {
        LOG_DEBUG("[TextureManager] Texture file list is empty.");
        return {m_placeholderTexture, GetSampler(randomName), randomName, randomName};
    }

    std::string prefix;
    if (lowerCaseName.length() > 7 && lowerCaseName.at(6) == '_')
    {
        prefix = lowerCaseName.substr(7);
    }

    if (prefix.empty())
    {
        // Just pick a random index.
        std::uniform_int_distribution<size_t> distribution(0, m_scannedTextureFiles.size() - 1);
        selectedFilename = m_scannedTextureFiles.at(distribution(rndEngine)).lowerCaseBaseName;
    }
    else
    {

        std::vector<ScannedFile> filteredFiles;
        auto prefixLength = prefix.length();
        std::copy_if(m_scannedTextureFiles.begin(), m_scannedTextureFiles.end(),
                     std::back_inserter(filteredFiles),
                     [&prefix, prefixLength](const ScannedFile& file) {
                         return file.lowerCaseBaseName.substr(0, prefixLength) == prefix;
                     });

        if (!filteredFiles.empty())
        {
            std::uniform_int_distribution<size_t> distribution(0, filteredFiles.size() - 1);
            selectedFilename = filteredFiles.at(distribution(rndEngine)).lowerCaseBaseName;
        }
    }

    // If a prefix was set and no file matched, filename can be empty.
    if (selectedFilename.empty())
    {
        LOG_DEBUG("[TextureManager] No random texture found. Prefix: \"" + prefix + "\".");
        // Like a missing regular texture: the shader still declares the sampler and compiles.
        return {m_placeholderTexture, GetSampler(randomName), randomName, randomName};
    }

    // Use selected filename to load the texture.
    auto desc = GetTexture(selectedFilename);

    // Create new descriptor with the original "rand00[_prefix]" name.
    return {desc.Texture(), desc.Sampler(), randomName, randomName};
}

void TextureManager::AddTextureFile(const std::string& fileName, const std::string& baseName)
{
    std::string lowerCaseBaseName = Utils::ToLower(baseName);

    ScannedFile file;
    file.filePath = fileName;
    file.lowerCaseBaseName = lowerCaseBaseName;

    m_scannedTextureFiles.push_back(std::move(file));
}

auto TextureManager::ScannedTextureFileNames() -> std::vector<std::string>
{
    ScanTextures();

    std::vector<std::string> names;
    names.reserve(m_scannedTextureFiles.size());
    for (const auto& file : m_scannedTextureFiles)
    {
        names.push_back(file.lowerCaseBaseName);
    }
    return names;
}

auto TextureManager::VolumeTextureNames() const -> std::set<std::string>
{
    std::set<std::string> names;
    for (const auto& texture : m_textures)
    {
        if (texture.second && texture.second->Type() == Device::TextureTarget::Texture3D)
        {
            names.insert(texture.first);
        }
    }
    return names;
}

auto TextureManager::UnqualifiedTextureName(const std::string& qualifiedName) -> std::string
{
    Device::WrapMode wrapMode{};
    Device::FilterMode filterMode{};
    std::string name;
    ExtractTextureSettings(qualifiedName, wrapMode, filterMode, name);
    return name;
}

void TextureManager::ExtractTextureSettings(std::string_view qualifiedName, Device::WrapMode& wrapMode, Device::FilterMode& filterMode, std::string& name)
{
    // Default mode for user textures is "fw" (bilinear filtering + wrap).
    wrapMode = Device::WrapMode::Repeat;
    filterMode = Device::FilterMode::Linear;

    if (qualifiedName.length() <= 3 || qualifiedName.at(2) != '_')
    {
        name.assign(qualifiedName);
        return;
    }

    // Milkdrop also removes the XY_ prefix in the case nothing matches.
    name.assign(qualifiedName.substr(3));

    // The two prefix letters, case-insensitive, in either order. No lower-cased copy of the name.
    const auto lower = [](char character) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    };
    const char first = lower(qualifiedName[0]);
    const char second = lower(qualifiedName[1]);
    const auto prefixIs = [first, second](char a, char b) {
        return (first == a && second == b) || (first == b && second == a);
    };

    if (prefixIs('f', 'c'))
    {
        wrapMode = Device::WrapMode::ClampToEdge;
    }
    else if (prefixIs('p', 'c'))
    {
        filterMode = Device::FilterMode::Nearest;
        wrapMode = Device::WrapMode::ClampToEdge;
    }
    else if (prefixIs('p', 'w'))
    {
        filterMode = Device::FilterMode::Nearest;
    }
    // "fw"/"wf" and anything else: the defaults.
}

void TextureManager::ScanTextures()
{
    if (!m_filesScanned)
    {
        FileScanner fileScanner = FileScanner(m_textureSearchPaths, m_extensions);

        using namespace std::placeholders;
        fileScanner.Scan(std::bind(&TextureManager::AddTextureFile, this, _1, _2));
        m_filesScanned = true;
    }
}

auto TextureManager::TextureFormatFromChannels(int channels) -> std::optional<Device::TextureFormat>
{
    switch (channels)
    {
        case 1:
            return Device::TextureFormat::R;
        case 2:
            return Device::TextureFormat::RG;
        case 3:
            return Device::TextureFormat::RGB;
        case 4:
            return Device::TextureFormat::RGBA;
        default:
            return std::nullopt;
    }
}

void TextureManager::SetTextureLoadCallback(TextureLoadCallback callback)
{
    m_textureLoadCallback = std::move(callback);
}

} // namespace Renderer
} // namespace libprojectM
