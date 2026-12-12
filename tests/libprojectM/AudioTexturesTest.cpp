/**
 * @file AudioTexturesTest.cpp
 * @brief The audio textures of [pm_ext] audio_tex=1 presets (#398 phase 1): sampler_pm_fft, sampler_pm_wave, sampler_pm_history.
 *
 * Without a GL context: which names mean an audio texture, and how a spectrum magnitude becomes a level.
 *
 * On a real GL context (SDL2 + a display, or xvfb-run): what each texture holds after a frame of a
 * known signal, that only held textures are computed, and, through the C API, that a preset with
 * audio_tex=1 samples them while the same shader in a preset without it does not.
 */

#include "HeadlessGlContext.hpp"
#include "TestGl.hpp"

#include <Audio/FrameAudioData.hpp>
#include <MilkdropPreset/AudioTextures.hpp>
#include <Renderer/Texture.hpp>
#include <Renderer/TextureManager.hpp>

#include <gtest/gtest.h>

#include <projectM-4/projectM.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using libprojectM::Audio::FrameAudioData;
using libprojectM::MilkdropPreset::AudioTextures;
using Kind = libprojectM::MilkdropPreset::AudioTextures::Kind;

namespace {

constexpr double Pi = 3.14159265358979323846;

/// The texel of pm_fft's log axis a bin (1/1024 of the sample rate each) lands on.
auto TexelOfBin(double bin) -> double
{
    return static_cast<double>(AudioTextures::Width) * std::log(bin) / std::log(static_cast<double>(AudioTextures::Width));
}

/// A frame whose channels are sines of @a period samples; @a amplitude 1 is full scale (PCM's ±128).
auto SineFrame(double period, double amplitude, double rightSign = 1.0) -> FrameAudioData
{
    FrameAudioData frame{};
    for (size_t sample = 0; sample < libprojectM::Audio::WaveformSamples; sample++)
    {
        auto const value = static_cast<float>(128.0 * amplitude * std::sin(2.0 * Pi * static_cast<double>(sample) / period));
        frame.waveformLeft[sample] = value;
        frame.waveformRight[sample] = static_cast<float>(rightSign) * value;
    }
    return frame;
}

auto Row(const std::vector<float>& image, int row) -> std::vector<float>
{
    return {image.begin() + static_cast<std::ptrdiff_t>(row) * AudioTextures::Width,
            image.begin() + static_cast<std::ptrdiff_t>(row + 1) * AudioTextures::Width};
}

auto ArgMax(const std::vector<float>& row) -> int
{
    return static_cast<int>(std::max_element(row.begin(), row.end()) - row.begin());
}

} // namespace

// ---- Without a GL context --------------------------------------------------------------------

TEST(AudioTextureNames, FindsTheThreeTexturesWithOrWithoutAPrefix)
{
    EXPECT_EQ(AudioTextures::Find("pm_fft"), Kind::Fft);
    EXPECT_EQ(AudioTextures::Find("PM_Wave"), Kind::Wave);
    EXPECT_EQ(AudioTextures::Find("pm_history"), Kind::History);
    EXPECT_EQ(AudioTextures::Find("fc_pm_fft"), Kind::Fft);
    EXPECT_EQ(AudioTextures::Find("PW_pm_history"), Kind::History);

    for (const char* other : {"fft", "pm_ffts", "fc_fft", "pm_depth", "main", "pm_", "", "xx_pm_wave_"})
    {
        EXPECT_FALSE(AudioTextures::Find(other).has_value()) << other;
    }

    EXPECT_EQ(AudioTextures::Name(Kind::History), "pm_history");
    EXPECT_EQ(AudioTextures::Rows(Kind::Fft), 2);
    EXPECT_EQ(AudioTextures::Rows(Kind::Wave), 2);
    EXPECT_EQ(AudioTextures::Rows(Kind::History), AudioTextures::HistoryRows);
}

TEST(AudioTextureLevel, DecibelsBelowAFullScaleSineMapTo0To1)
{
    auto const full = AudioTextures::FullScaleMagnitude;
    EXPECT_FLOAT_EQ(AudioTextures::Level(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(AudioTextures::Level(full), 1.0f) << "0 dB is above MaxDecibels: clamped";
    EXPECT_NEAR(AudioTextures::Level(full * std::pow(10.0f, AudioTextures::MaxDecibels / 20.0f)), 1.0f, 1e-4f);
    EXPECT_NEAR(AudioTextures::Level(full * std::pow(10.0f, AudioTextures::MinDecibels / 20.0f)), 0.0f, 1e-4f);
    EXPECT_NEAR(AudioTextures::Level(full * std::pow(10.0f, -45.0f / 20.0f)), 0.5f, 1e-4f);
    EXPECT_FLOAT_EQ(AudioTextures::Level(full * 1e-6f), 0.0f) << "-120 dB";
}

// ---- On a GL context -------------------------------------------------------------------------

namespace {

class AudioTexturesGpuTest : public testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            return;
        }
        s_context = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!s_context->Valid() || !s_context->InitializeGlad())
        {
            s_context.reset();
        }
    }

    static void TearDownTestSuite()
    {
        s_context.reset();
    }

    void SetUp() override
    {
        if (s_context == nullptr || !s_context->MakeCurrent())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
        m_textureManager = std::make_unique<libprojectM::Renderer::TextureManager>(std::vector<std::string>{});
        m_textures = std::make_unique<AudioTextures>();
    }

    void TearDown() override
    {
        m_textures.reset();
        m_textureManager.reset();
    }

    auto Hold(const std::string& samplerName) -> libprojectM::Renderer::TextureSamplerDescriptor
    {
        return m_textures->Descriptor(samplerName, *m_textureManager);
    }

    static std::unique_ptr<libprojectM::Test::HeadlessGlContext> s_context;
    std::unique_ptr<libprojectM::Renderer::TextureManager> m_textureManager;
    std::unique_ptr<AudioTextures> m_textures;
};

std::unique_ptr<libprojectM::Test::HeadlessGlContext> AudioTexturesGpuTest::s_context;

} // namespace

TEST_F(AudioTexturesGpuTest, DescriptorsAreR16FAtTheirSizeAndNameTheirTexsize)
{
    auto const fft = Hold("pm_fft");
    auto const history = Hold("pw_pm_history");
    ASSERT_NE(fft.Texture(), nullptr);
    EXPECT_EQ(fft.Texture()->Width(), AudioTextures::Width);
    EXPECT_EQ(fft.Texture()->Height(), 2);
    EXPECT_EQ(history.Texture()->Height(), AudioTextures::HistoryRows);
    EXPECT_EQ(fft.SamplerUniform(), "sampler_pm_fft");
    EXPECT_EQ(history.SamplerUniform(), "sampler_pw_pm_history");
    EXPECT_NE(fft.TexSizeDeclaration().find("texsize_pm_fft"), std::string::npos);
    EXPECT_NE(history.TexSizeDeclaration().find("texsize_pm_history"), std::string::npos);

    // Unprefixed: clamped and bilinear; a prefix picks its own modes.
    using libprojectM::Renderer::Device::FilterMode;
    using libprojectM::Renderer::Device::WrapMode;
    EXPECT_EQ(fft.Sampler()->WrapMode(), WrapMode::ClampToEdge);
    EXPECT_EQ(fft.Sampler()->FilterMode(), FilterMode::Linear);
    EXPECT_EQ(history.Sampler()->WrapMode(), WrapMode::Repeat);
    EXPECT_EQ(history.Sampler()->FilterMode(), FilterMode::Nearest);

    EXPECT_EQ(Hold("PM_FFT").Texture(), fft.Texture()) << "one texture per kind, whatever the spelling";
}

TEST_F(AudioTexturesGpuTest, OnlyHeldTexturesAreComputed)
{
    m_textures->Update(SineFrame(32.0, 1.0), 1.0 / 60.0);
    for (auto kind : {Kind::Fft, Kind::Wave, Kind::History})
    {
        EXPECT_FALSE(m_textures->Referenced(kind));
        auto const& image = m_textures->Image(kind);
        EXPECT_TRUE(std::all_of(image.begin(), image.end(), [](float value) { return value == 0.0f; }));
    }

    {
        auto const wave = Hold("pm_wave");
        EXPECT_TRUE(m_textures->Referenced(Kind::Wave));
        EXPECT_FALSE(m_textures->Referenced(Kind::Fft));
        m_textures->Update(SineFrame(32.0, 1.0), 1.0 / 60.0);
        EXPECT_NE(m_textures->Image(Kind::Wave)[8], 0.0f);
        auto const& fft = m_textures->Image(Kind::Fft);
        EXPECT_TRUE(std::all_of(fft.begin(), fft.end(), [](float value) { return value == 0.0f; }));
    }
    EXPECT_FALSE(m_textures->Referenced(Kind::Wave)) << "the descriptor is gone: no shader holds it";
}

TEST_F(AudioTexturesGpuTest, ASineLandsOnItsTexelAtItsLevel)
{
    auto const fft = Hold("pm_fft");
    // -30 dB, below the clamp at MaxDecibels: the peak is a single texel. Each texel is 1/57 octave.
    auto const amplitude = std::pow(10.0, -30.0 / 20.0);
    for (double const period : {64.0, 32.0, 8.0, 3.0})
    {
        m_textures->Update(SineFrame(period, amplitude), 1.0 / 60.0);
        auto const row = Row(m_textures->Image(Kind::Fft), 0);
        auto const expected = TexelOfBin(1024.0 / period);
        EXPECT_NEAR(ArgMax(row), expected, 2.0) << "period " << period;
        // (-30 + 80) / 70, within the Hann window's scalloping (< 1.5 dB).
        EXPECT_NEAR(row[ArgMax(row)], 50.0f / 70.0f, 1.5f / 70.0f) << "period " << period;
        // Two octaves down the window has let next to nothing through. Below bin 8 (two octaves
        // above the lowest texel) a 480-sample window cannot tell frequencies apart: not checked.
        auto const far = static_cast<int>(expected) - AudioTextures::Width / 9 * 2;
        if (1024.0 / period / 4.0 >= 8.0)
        {
            EXPECT_EQ(row[far], 0.0f) << "period " << period;
        }
    }

    // Full scale is above MaxDecibels: clamped.
    m_textures->Update(SineFrame(32.0, 1.0), 1.0 / 60.0);
    auto const row = Row(m_textures->Image(Kind::Fft), 0);
    EXPECT_FLOAT_EQ(row[ArgMax(row)], 1.0f);

    m_textures->Update(FrameAudioData{}, 1.0 / 60.0);
    auto const silence = Row(m_textures->Image(Kind::Fft), 0);
    EXPECT_TRUE(std::all_of(silence.begin(), silence.end(), [](float value) { return value == 0.0f; }));
}

TEST_F(AudioTexturesGpuTest, ADcOffsetDoesNotLightTheBass)
{
    auto const fft = Hold("pm_fft");
    FrameAudioData frame{};
    std::fill(frame.waveformLeft.begin(), frame.waveformLeft.end(), 64.0f);
    std::fill(frame.waveformRight.begin(), frame.waveformRight.end(), 64.0f);
    m_textures->Update(frame, 1.0 / 60.0);
    auto const row = Row(m_textures->Image(Kind::Fft), 0);
    EXPECT_TRUE(std::all_of(row.begin(), row.end(), [](float value) { return value == 0.0f; }));
}

TEST_F(AudioTexturesGpuTest, RowOneIsSmoothedIndependentOfTheFrameRate)
{
    auto const fft = Hold("pm_fft");
    m_textures->Update(SineFrame(32.0, 1.0), 1.0 / 60.0);
    auto const peak = ArgMax(Row(m_textures->Image(Kind::Fft), 0));
    EXPECT_FLOAT_EQ(m_textures->Image(Kind::Fft)[AudioTextures::Width + peak], 1.0f) << "the first frame starts the smoothing at its level";

    // Silence: row 0 drops at once, row 1 keeps 0.8 per 1/60 s.
    m_textures->Update(FrameAudioData{}, 1.0 / 60.0);
    EXPECT_FLOAT_EQ(m_textures->Image(Kind::Fft)[peak], 0.0f);
    EXPECT_NEAR(m_textures->Image(Kind::Fft)[AudioTextures::Width + peak], 0.8f, 1e-3f);

    // Two 1/120 s frames decay as much as one 1/60 s frame.
    m_textures->Update(FrameAudioData{}, 1.0 / 120.0);
    m_textures->Update(FrameAudioData{}, 1.0 / 120.0);
    EXPECT_NEAR(m_textures->Image(Kind::Fft)[AudioTextures::Width + peak], 0.64f, 1e-3f);
}

TEST_F(AudioTexturesGpuTest, HistoryIsNewestFirstAndStartsOverAfterAGap)
{
    std::optional<libprojectM::Renderer::TextureSamplerDescriptor> history = Hold("pm_history");
    auto const amplitude = std::pow(10.0, -30.0 / 20.0);
    for (double const period : {64.0, 16.0, 4.0})
    {
        m_textures->Update(SineFrame(period, amplitude), 1.0 / 60.0);
    }
    auto const& image = m_textures->Image(Kind::History);
    EXPECT_NEAR(ArgMax(Row(image, 0)), TexelOfBin(1024.0 / 4.0), 2.0);
    EXPECT_NEAR(ArgMax(Row(image, 1)), TexelOfBin(1024.0 / 16.0), 2.0);
    EXPECT_NEAR(ArgMax(Row(image, 2)), TexelOfBin(1024.0 / 64.0), 2.0);
    auto const fourth = Row(image, 3);
    EXPECT_TRUE(std::all_of(fourth.begin(), fourth.end(), [](float value) { return value == 0.0f; }));

    // Released for a frame, then held again: the old rows belong to another moment.
    history.reset();
    m_textures->Update(SineFrame(8.0, 1.0), 1.0 / 60.0);
    history = Hold("pm_history");
    m_textures->Update(SineFrame(8.0, amplitude), 1.0 / 60.0);
    EXPECT_NEAR(ArgMax(Row(image, 0)), TexelOfBin(1024.0 / 8.0), 2.0);
    auto const second = Row(image, 1);
    EXPECT_TRUE(std::all_of(second.begin(), second.end(), [](float value) { return value == 0.0f; }));
}

TEST_F(AudioTexturesGpuTest, WaveRowsAreTheChannelsScaledToPlusMinusOne)
{
    auto const wave = Hold("pm_wave");
    auto const frame = SineFrame(48.0, 0.5, -1.0);
    m_textures->Update(frame, 1.0 / 60.0);
    auto const& image = m_textures->Image(Kind::Wave);
    EXPECT_FLOAT_EQ(image[0], frame.waveformLeft[0] / 128.0f);
    EXPECT_FLOAT_EQ(image[AudioTextures::Width - 1], frame.waveformLeft[libprojectM::Audio::WaveformSamples - 1] / 128.0f);
    EXPECT_FLOAT_EQ(image[AudioTextures::Width - 1 + AudioTextures::Width], frame.waveformRight[libprojectM::Audio::WaveformSamples - 1] / 128.0f);
    for (int texel = 0; texel < AudioTextures::Width; texel++)
    {
        EXPECT_FLOAT_EQ(image[AudioTextures::Width + texel], -image[texel]) << texel;
        EXPECT_LE(std::abs(image[texel]), 0.5f + 1e-5f) << texel;
    }
}

// ---- Through the C API, with presets ---------------------------------------------------------

namespace {

constexpr int kWidth = 32;
constexpr int kHeight = 32;

class TargetFramebuffer
{
public:
    TargetFramebuffer()
    {
        glGenTextures(1, &m_texture);
        glBindTexture(GL_TEXTURE_2D, m_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &m_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    ~TargetFramebuffer()
    {
        glDeleteFramebuffers(1, &m_framebuffer);
        glDeleteTextures(1, &m_texture);
    }

    TargetFramebuffer(const TargetFramebuffer&) = delete;
    auto operator=(const TargetFramebuffer&) -> TargetFramebuffer& = delete;

    auto Id() const -> GLuint
    {
        return m_framebuffer;
    }

    /** @brief The RGB of the center pixel. */
    auto Center() const -> std::vector<int>
    {
        uint8_t pixel[4]{};
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_framebuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(kWidth / 2, kHeight / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        return {pixel[0], pixel[1], pixel[2]};
    }

private:
    GLuint m_texture{0};
    GLuint m_framebuffer{0};
};

auto Near(const std::vector<int>& actual, std::vector<int> expected, int tolerance = 4) -> testing::AssertionResult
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

/// A preset whose composite shader outputs @a expression over a neutral warp; @a ext is its [pm_ext] section, if any.
auto CompositePreset(const std::string& expression, const std::string& ext) -> std::string
{
    std::string text = "[preset00]\nMILKDROP_PRESET_VERSION=201\nPSVERSION=3\nPSVERSION_WARP=3\nPSVERSION_COMP=3\n";
    text += "fDecay=1\nzoom=1\nrot=0\nwarp=0\nwave_a=0\nnWaveMode=0\n";
    text += "comp_1=`shader_body\n";
    text += "comp_2=`{\n";
    text += "comp_3=`    ret = " + expression + ";\n";
    text += "comp_4=`}\n";
    text += ext;
    return text;
}

constexpr auto AudioExt = "[pm_ext]\npm_ext_version=1\naudio_tex=1\n";

class AudioTexturePresetTest : public testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            return;
        }
        s_context = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!s_context->Valid() || !s_context->InitializeGlad())
        {
            s_context.reset();
        }
    }

    static void TearDownTestSuite()
    {
        s_context.reset();
    }

    void SetUp() override
    {
        if (s_context == nullptr || !s_context->MakeCurrent())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
        m_dir = std::filesystem::temp_directory_path() / ("pm-audio-tex-test-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
        std::filesystem::create_directories(m_dir);

        m_instance = projectm_create();
        if (m_instance == nullptr)
        {
            GTEST_SKIP() << "projectm_create() is unavailable with this context";
        }
        std::string const dir = m_dir.string();
        const char* paths[] = {dir.c_str()};
        projectm_set_texture_search_paths(m_instance, paths, 1);
        projectm_set_window_size(m_instance, kWidth, kHeight);
        projectm_set_preset_duration(m_instance, 3600.0);
        projectm_set_soft_cut_duration(m_instance, 0.0);
        m_target = std::make_unique<TargetFramebuffer>();
    }

    void TearDown() override
    {
        m_target.reset();
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
        std::error_code ignored;
        std::filesystem::remove_all(m_dir, ignored);
    }

    void LoadPreset(const std::string& name, const std::string& text)
    {
        auto const path = (m_dir / name).string();
        {
            std::ofstream preset(path);
            preset << text;
        }
        projectm_load_preset_file(m_instance, path.c_str(), false);
    }

    /// Renders a few frames, each after a frame of @a period-sample sine (0: a constant @a amplitude), and reads the center.
    auto Render(double period, double amplitude) -> std::vector<int>
    {
        std::vector<float> samples(2 * 1024);
        for (int i = 0; i < 6; i++, m_frame++)
        {
            for (size_t sample = 0; sample < samples.size() / 2; sample++, m_sample++)
            {
                auto const value = period > 0.0 ? amplitude * std::sin(2.0 * Pi * static_cast<double>(m_sample) / period) : amplitude;
                samples[2 * sample] = static_cast<float>(value);
                samples[2 * sample + 1] = static_cast<float>(value);
            }
            projectm_pcm_add_float(m_instance, samples.data(), static_cast<unsigned int>(samples.size() / 2), PROJECTM_STEREO);
            projectm_set_frame_time(m_instance, static_cast<double>(m_frame) / 60.0);
            projectm_opengl_render_frame_fbo(m_instance, m_target->Id());
        }
        return m_target->Center();
    }

    static std::unique_ptr<libprojectM::Test::HeadlessGlContext> s_context;
    std::filesystem::path m_dir;
    projectm_handle m_instance{nullptr};
    std::unique_ptr<TargetFramebuffer> m_target;
    int m_frame{0};
    uint64_t m_sample{0};
};

std::unique_ptr<libprojectM::Test::HeadlessGlContext> AudioTexturePresetTest::s_context;

} // namespace

TEST_F(AudioTexturePresetTest, SizesAreBound)
{
    LoadPreset("sizes.milk", CompositePreset("float3(texsize_pm_fft.x / 1024.0, texsize_pm_history.y / 256.0, texsize_pm_wave.y / 4.0)", AudioExt));
    EXPECT_TRUE(Near(Render(0.0, 0.0), {128, 128, 128}));
}

TEST_F(AudioTexturePresetTest, TheWaveformShowsInPmWave)
{
    // A constant 0.5 on both channels: every texel of both rows is 0.5.
    LoadPreset("wave.milk", CompositePreset("float3(tex2D(sampler_pm_wave, float2(0.5, 0.25)).x, tex2D(sampler_pm_wave, float2(0.3, 0.75)).x, 0)", AudioExt));
    EXPECT_TRUE(Near(Render(0.0, 0.5), {128, 128, 0}));
    EXPECT_TRUE(Near(Render(0.0, 0.25), {64, 64, 0}));
}

TEST_F(AudioTexturePresetTest, ASineLightsItsTexelInPmFftAndPmHistory)
{
    // A period of 32 samples is FFT bin 32: texel 512 * ln(32) / ln(512).
    auto const u = std::to_string((TexelOfBin(32.0) + 0.5) / AudioTextures::Width);
    LoadPreset("fft.milk", CompositePreset("float3(tex2D(sampler_pm_fft, float2(" + u + ", 0.25)).x, "
                                                                                        "tex2D(sampler_pm_fft, float2(0.05, 0.75)).x, "
                                                                                        "tex2D(sampler_pm_history, float2(" +
                                               u + ", 3.5 / 128.0)).x)",
                                           AudioExt));
    EXPECT_TRUE(Near(Render(32.0, 1.0), {255, 0, 255}, 10)) << "full scale at its texel, nothing at the far bass end, and 3 frames ago too";
}

TEST_F(AudioTexturePresetTest, OnlyPresetsThatAskGetTheAudioTextures)
{
    // Without [pm_ext] audio_tex=1, "pm_fft" is the texture name "fft" with the prefix "pm": no
    // such file, the black placeholder, as before the extension existed.
    auto const expression = std::string("float3(tex2D(sampler_pm_wave, float2(0.5, 0.25)).x, 0.25, 0)");
    LoadPreset("plain.milk", CompositePreset(expression, ""));
    EXPECT_TRUE(Near(Render(0.0, 0.5), {0, 64, 0}));

    LoadPreset("off.milk", CompositePreset(expression, "[pm_ext]\npm_ext_version=1\naudio_tex=0\n"));
    EXPECT_TRUE(Near(Render(0.0, 0.5), {0, 64, 0}));

    LoadPreset("on.milk", CompositePreset(expression, AudioExt));
    EXPECT_TRUE(Near(Render(0.0, 0.5), {128, 64, 0}));
}
