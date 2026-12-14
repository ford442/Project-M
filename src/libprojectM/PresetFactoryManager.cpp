#include "PresetFactoryManager.hpp"

#include "Utils.hpp"

#include <MilkdropPreset/Factory.hpp>

#include <Logging.hpp>

#include <cassert>
#include <iostream>
#include <sstream>
#include <utility>

namespace libprojectM {

void PresetFactoryManager::ClearFactories()
{
    m_factoryMap.clear();
    m_factoryList.clear();
}

void PresetFactoryManager::initialize()
{
    ClearFactories();

    auto milkdropFactory = std::make_unique<MilkdropPreset::Factory>();
    const auto extensions = milkdropFactory->supportedExtensions();
    registerFactory(extensions, std::move(milkdropFactory));
}

void PresetFactoryManager::registerFactory(const std::string& extensions, std::unique_ptr<PresetFactory> ownedFactory)
{
    assert(ownedFactory);
    auto* factory = ownedFactory.get();

    // Current behavior if an extension conflict occurs is to override the previous once
    std::stringstream ss(extensions);
    std::string extension;

    m_factoryList.push_back(std::move(ownedFactory));

    while (ss >> extension)
    {
        if (m_factoryMap.count(extension))
        {
            LOG_ERROR("[PresetFactoryManager] Warning: extension \"" + extension + "\" already has a factory. New factory handler ignored.");
        }
        else
        {
            m_factoryMap.insert(std::make_pair(extension, factory));
        }
    }
}


std::unique_ptr<Preset> PresetFactoryManager::CreatePresetFromFile(const std::string& filename)
{
    try
    {
        std::string extension = "." + ParseExtension(filename);

        // "idle://" without a preset name has no extension. It loads the idle preset, which is a Milkdrop preset.
        static const std::string idleProtocol{"idle://"};
        if (extension == "." && filename.compare(0, idleProtocol.length(), idleProtocol) == 0)
        {
            extension = ".milk";
        }

        return factory(extension).LoadPresetFromFile(filename);
    }
    catch (const PresetFactoryException&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        throw PresetFactoryException(e.what());
    }
    catch (...)
    {
        throw PresetFactoryException("[PresetFactoryManager] Uncaught preset factory exception.");
    }
}

std::unique_ptr<Preset> PresetFactoryManager::CreatePresetFromStream(const std::string& extension, std::istream& data)
{
    try
    {
        return factory(extension).LoadPresetFromStream(data);
    }
    catch (const PresetFactoryException&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        throw PresetFactoryException(e.what());
    }
    catch (...)
    {
        throw PresetFactoryException("[PresetFactoryManager] Uncaught preset factory exception.");
    }
}

std::unique_ptr<PreparedPreset> PresetFactoryManager::PreparePresetFromFile(const std::string& filename,
                                                                           const PresetPrepareContext& context) const
{
    try
    {
        const std::string extension = "." + ParseExtension(filename);

        return ConstFactory(extension).PreparePresetFromFile(filename, context);
    }
    catch (const PresetFactoryException&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        throw PresetFactoryException(e.what());
    }
    catch (...)
    {
        throw PresetFactoryException("[PresetFactoryManager] Uncaught preset factory exception.");
    }
}

std::unique_ptr<PreparedPreset> PresetFactoryManager::PreparePresetFromStream(const std::string& extension, std::istream& data,
                                                                             const PresetPrepareContext& context) const
{
    try
    {
        return ConstFactory(extension).PreparePresetFromStream(data, context);
    }
    catch (const PresetFactoryException&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        throw PresetFactoryException(e.what());
    }
    catch (...)
    {
        throw PresetFactoryException("[PresetFactoryManager] Uncaught preset factory exception.");
    }
}

auto PresetFactoryManager::ConstFactory(const std::string& extension) const -> const PresetFactory&
{
    const auto factory = m_factoryMap.find(extension);
    if (factory == m_factoryMap.end())
    {
        std::string error = "[PresetFactoryManager] No preset factory associated with extension \"";
        error += extension;
        error += "\"";
        LOG_ERROR(error);
        throw PresetFactoryException(error);
    }

    return *factory->second;
}

PresetFactory& PresetFactoryManager::factory(const std::string& extension)
{
    if (!extensionHandled(extension))
    {
        std::string error = "[PresetFactoryManager] No preset factory associated with extension \"";
        error += extension;
        error += "\"";
        LOG_ERROR(error);
        throw PresetFactoryException(error);
    }

    return *m_factoryMap[extension];
}

bool PresetFactoryManager::extensionHandled(const std::string& extension) const
{
    return m_factoryMap.count(extension);
}

std::vector<std::string> PresetFactoryManager::extensionsHandled() const
{
    std::vector<std::string> retval;
    for (auto const& element : m_factoryMap)
    {
        retval.push_back(element.first);
    }
    return retval;
}

//CPP17: std::filesystem::path::extension
auto PresetFactoryManager::ParseExtension(const std::string& filename) -> std::string
{
    const auto start = filename.find_last_of('.');

    if (start == std::string::npos || start >= (filename.length() - 1)) {
        return "";
    }

    return Utils::ToLower(filename.substr(start + 1, filename.length()));
}

} // namespace libprojectM
