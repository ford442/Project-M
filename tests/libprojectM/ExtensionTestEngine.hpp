/**
 * @file ExtensionTestEngine.hpp
 * @brief Renders presets with [pm_ext] blocks and reads pixels back, for the GPU tests of each block (#417).
 *
 * Draws through TestDevice, so the suites that use it run on GL and, with PROJECTM_TEST_DEVICE=wgpu, on WebGPU.
 */
#pragma once

#include "TestDevice.hpp"

#include <gtest/gtest.h>

#include <projectM-4/projectM.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace libprojectM {
namespace Test {

/** @brief The keys every test preset starts with: no waves, no borders, no motion, no decay. */
inline auto ExtensionPresetHead() -> std::string
{
    return "MILKDROP_PRESET_VERSION=201\nPSVERSION=3\nPSVERSION_WARP=3\nPSVERSION_COMP=3\n[preset00]\n"
           "fDecay=1\nfGammaAdj=1\nzoom=1\nrot=0\nwarp=0\nfWaveAlpha=0\nob_size=0\nib_size=0\nmv_a=0\nbTexWrap=0\n";
}

/** @brief Numbered shader lines: PREFIX1=`line ... */
inline auto ShaderLines(const std::string& prefix, const std::string& code) -> std::string
{
    std::string lines;
    std::istringstream stream(code);
    std::string line;
    for (int number = 1; std::getline(stream, line); number++)
    {
        lines += prefix;
        lines += std::to_string(number);
        lines += "=`";
        lines += line;
        lines += "\n";
    }
    return lines;
}

/** @brief A rendered frame, addressed like the preset's uv: v = 0 is the top. */
struct Frame {
    int width{};
    int height{};
    std::vector<uint8_t> pixels; //!< RGBA, bottom row first.

    auto At(double u, double v) const -> std::array<int, 3>
    {
        const int column = std::clamp(static_cast<int>(u * width), 0, width - 1);
        const int row = std::clamp(static_cast<int>((1.0 - v) * height), 0, height - 1);
        const auto* pixel = &pixels[(static_cast<size_t>(row) * width + column) * 4];
        return {pixel[0], pixel[1], pixel[2]};
    }

    /** @brief The mean of one channel over the frame. */
    auto Mean(int channel) const -> double
    {
        double sum = 0.0;
        for (size_t index = channel; index < pixels.size(); index += 4)
        {
            sum += pixels[index];
        }
        return sum / (static_cast<double>(width) * height);
    }
};

inline auto Near(const std::array<int, 3>& actual, const std::array<int, 3>& expected, int tolerance = 3) -> testing::AssertionResult
{
    for (size_t channel = 0; channel < 3; channel++)
    {
        if (std::abs(actual[channel] - expected[channel]) > tolerance)
        {
            return testing::AssertionFailure() << "got (" << actual[0] << ", " << actual[1] << ", " << actual[2]
                                               << "), expected (" << expected[0] << ", " << expected[1] << ", " << expected[2] << ")";
        }
    }
    return testing::AssertionSuccess();
}

/** @brief A directory for a test's files, deleted with them. */
class TemporaryDirectory
{
public:
    explicit TemporaryDirectory(const std::string& name)
        : m_path(std::filesystem::temp_directory_path() / (name + "-" + std::to_string(std::random_device{}())))
    {
        std::filesystem::create_directories(m_path);
    }

    ~TemporaryDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    auto operator=(const TemporaryDirectory&) -> TemporaryDirectory& = delete;

    auto Path() const -> const std::filesystem::path&
    {
        return m_path;
    }

    void Write(const std::string& name, const std::string& contents) const
    {
        std::ofstream(m_path / name, std::ios::binary) << contents;
    }

    /** @brief Writes an uncompressed 32-bit TGA. @p pixels are RGBA, the top row first. */
    void WriteTga(const std::string& name, uint8_t width, uint8_t height, const std::vector<std::array<uint8_t, 4>>& pixels) const
    {
        std::string file{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, static_cast<char>(width), 0, static_cast<char>(height), 0, 32, 0x28};
        for (const auto& pixel : pixels)
        {
            for (const int channel : {2, 1, 0, 3})
            {
                file += static_cast<char>(pixel.at(channel));
            }
        }
        Write(name, file);
    }

private:
    std::filesystem::path m_path;
};

/** @brief One engine rendering into a TestTarget, recording switch failures and log lines. */
class ExtensionTestEngine
{
public:
    explicit ExtensionTestEngine(TestDevice& device, int width = 64, int height = 64)
        : ExtensionTestEngine(device.CreateInstance(), width, height)
    {
    }

    /** @brief Takes over an instance. */
    explicit ExtensionTestEngine(projectm_handle instance, int width = 64, int height = 64)
        : m_width(width)
        , m_height(height)
        , m_instance(instance)
        , m_target(width, height)
    {
        if (m_instance == nullptr)
        {
            return;
        }
        projectm_set_window_size(m_instance, width, height);
        projectm_set_preset_duration(m_instance, 3600.0);
        projectm_set_soft_cut_duration(m_instance, 0.0);
        projectm_set_preset_switch_failed_event_callback(
            m_instance, [](const char*, const char* message, void* user) {
                static_cast<ExtensionTestEngine*>(user)->m_failures.emplace_back(message);
            },
            this);
        projectm_set_instance_log_callback(
            m_instance, [](const char* message, projectm_log_level, void* user) {
                static_cast<ExtensionTestEngine*>(user)->m_log += std::string(message) + "\n";
            },
            this);
        projectm_set_instance_log_level(m_instance, PROJECTM_LOG_LEVEL_INFO);
    }

    ~ExtensionTestEngine()
    {
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
    }

    ExtensionTestEngine(const ExtensionTestEngine&) = delete;
    auto operator=(const ExtensionTestEngine&) -> ExtensionTestEngine& = delete;

    auto Valid() const -> bool
    {
        return m_instance != nullptr;
    }

    auto Handle() const -> projectm_handle
    {
        return m_instance;
    }

    /** @brief Where presets' images are looked for. Drops every loaded texture. */
    void SetTextureDirectory(const std::filesystem::path& path)
    {
        const auto text = path.string();
        const char* paths[] = {text.c_str()};
        projectm_set_texture_search_paths(m_instance, paths, 1);
    }

    void Load(const std::string& preset)
    {
        projectm_load_preset_data(m_instance, preset.c_str(), false);
    }

    /** @brief Loads through the background-preparation path (preset_prepare.h). */
    void LoadPrepared(const std::string& preset)
    {
        auto* job = projectm_preset_prepare_begin_data(m_instance, preset.c_str());
        ASSERT_NE(job, nullptr);
        projectm_preset_prepare_run(job);
        projectm_load_prepared_preset(m_instance, job, false);
        while (projectm_poll_pending_preset(m_instance))
        {
        }
    }

    /** @brief Renders @p frames frames at 60 fps and returns the last one. */
    auto Render(int frames) -> Frame
    {
        for (int frame = 0; frame < frames; frame++)
        {
            projectm_set_frame_time(m_instance, static_cast<double>(m_frame++) / 60.0);
            projectm_opengl_render_frame_fbo(m_instance, m_target.Id());
        }
        return {m_width, m_height, m_target.Read()};
    }

    auto Stats() const -> projectm_extension_stats
    {
        projectm_extension_stats stats{};
        stats.struct_size = sizeof(stats);
        EXPECT_TRUE(projectm_get_extension_stats(m_instance, &stats));
        return stats;
    }

    auto Failures() const -> const std::vector<std::string>&
    {
        return m_failures;
    }

    /** @brief The engine's log since it was created. */
    auto Log() const -> const std::string&
    {
        return m_log;
    }

private:
    int m_width;
    int m_height;
    projectm_handle m_instance{nullptr};
    TestTarget m_target;
    std::vector<std::string> m_failures;
    std::string m_log;
    int m_frame{0};
};

/** @brief The fixture: one device per suite, and no GL or WebGPU error in any test. */
class ExtensionRenderTest : public testing::Test
{
protected:
    void SetUp() override
    {
        m_device = TestDevice::Create();
        if (m_device == nullptr)
        {
            GTEST_SKIP() << "could not create a headless render device";
        }
        m_device->TakeErrors();
    }

    void TearDown() override
    {
        m_engine.reset();
        if (m_device != nullptr)
        {
            EXPECT_EQ(m_device->TakeErrors(), 0u) << "the device reported errors";
        }
        m_device.reset();
    }

    /** @brief The test's engine, created on first use. */
    auto Engine() -> ExtensionTestEngine&
    {
        if (!m_engine)
        {
            m_engine = std::make_unique<ExtensionTestEngine>(*m_device);
        }
        return *m_engine;
    }

    /** @brief A fixture of presets/tests/ext/. */
    static auto Fixture(const std::string& name) -> std::string
    {
        std::ifstream file(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext/" + name, std::ios::binary);
        std::stringstream contents;
        contents << file.rdbuf();
        EXPECT_FALSE(contents.str().empty()) << name;
        return contents.str();
    }

    /** @brief A fixture's text without its [pm_ext] section: what a player that does not know it renders. */
    static auto WithoutExtensions(const std::string& preset) -> std::string
    {
        return preset.substr(0, preset.find("[pm_ext]"));
    }

    std::unique_ptr<TestDevice> m_device;
    std::unique_ptr<ExtensionTestEngine> m_engine;
};

} // namespace Test
} // namespace libprojectM
