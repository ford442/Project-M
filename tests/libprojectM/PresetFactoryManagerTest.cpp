#include <gtest/gtest.h>

#include <EngineContext.hpp>
#include <PreparedPreset.hpp>
#include <PresetFactoryManager.hpp>

#include <memory>
#include <string>

using libprojectM::PresetFactoryException;
using libprojectM::PresetFactoryManager;
using libprojectM::PresetPrepareContext;

// "idle://" alone has no extension to pick a factory by. Every load goes through PreparePresetFromFile().
TEST(PresetFactoryManager, PreparesTheIdlePresetWithoutAName)
{
    PresetFactoryManager manager;
    manager.initialize();

    PresetPrepareContext context;
    context.engineContext = std::make_shared<libprojectM::EngineContext>();
    for (const std::string url : {"idle://", "idle://Geiss & Sperl - Feedback (projectM idle HDR mix).milk"})
    {
        EXPECT_NE(manager.PreparePresetFromFile(url, context), nullptr) << url;
    }
}

TEST(PresetFactoryManager, RejectsOtherNamesWithoutAnExtension)
{
    PresetFactoryManager manager;
    manager.initialize();

    EXPECT_THROW(manager.PreparePresetFromFile("no-extension", PresetPrepareContext{}), PresetFactoryException);
}
