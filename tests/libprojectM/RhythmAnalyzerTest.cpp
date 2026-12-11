/**
 * Tempo, beat-phase, bar and section tests for Audio::RhythmAnalyzer.
 *
 * Every signal is synthesized at test time (no audio fixtures) and goes through the real
 * PCM path: PCM::Add() in frame-sized chunks, PCM::UpdateFrameAudioData() (FFT) and
 * PCM::UpdateRhythmAnalysis(), exactly as ProjectM::RenderFrame() drives it.
 */
#include "Audio/PCM.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <random>
#include <sstream>
#include <vector>

using libprojectM::Audio::PCM;
using libprojectM::Audio::RhythmAnalyzer;
using libprojectM::Audio::RhythmInfo;

namespace {

constexpr double kSampleRate = 44100.0;
constexpr double kPi = 3.14159265358979323846;

/** @brief Adds a decaying event into a signal buffer starting at a given time. */
void AddEvent(std::vector<float>& signal, double start, double seconds, const std::function<float(double)>& shape)
{
    const auto first = static_cast<std::int64_t>(std::ceil(start * kSampleRate));
    const auto last = static_cast<std::int64_t>((start + seconds) * kSampleRate);
    for (std::int64_t index = std::max<std::int64_t>(first, 0); index < last && index < static_cast<std::int64_t>(signal.size()); index++)
    {
        signal[static_cast<size_t>(index)] += shape(static_cast<double>(index) / kSampleRate - start);
    }
}

/** @brief A beat section: kick (+click) on the beat, hi-hat on the (optionally swung) off-beat. */
struct Pattern {
    double bpm{120.0};
    double start{0.0};          //!< First beat.
    double end{20.0};           //!< No beats at or after this time.
    double offbeat{0.0};        //!< Off-beat hi-hat position in the beat (0.5 straight, ~0.62 swung), 0 = none.
    double jitterSeconds{0.0};  //!< Gaussian timing jitter of every hit.
    bool accentDownbeat{false}; //!< Louder kick on every fourth beat.
};

void RenderPattern(std::vector<float>& signal, const Pattern& pattern, std::mt19937& random)
{
    std::normal_distribution<double> jitter(0.0, pattern.jitterSeconds > 0.0 ? pattern.jitterSeconds : 1e-12);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    const double period = 60.0 / pattern.bpm;

    int beat = 0;
    for (double time = pattern.start; time < pattern.end; time = pattern.start + (++beat) * period)
    {
        const float level = pattern.accentDownbeat && beat % 4 == 0 ? 0.9f : 0.55f;
        const double kickTime = time + (pattern.jitterSeconds > 0.0 ? jitter(random) : 0.0);
        AddEvent(signal, kickTime, 0.25, [level, &noise, &random](double t) {
            // Pitch drops from 180 Hz to 50 Hz over the first ~50 ms, like a typical kick drum.
            const double body = std::sin(2.0 * kPi * (50.0 * t + 130.0 * 0.03 * (1.0 - std::exp(-t / 0.03)))) * std::exp(-t / 0.09);
            const double click = noise(random) * std::exp(-t / 0.004) * 0.5;
            return static_cast<float>(level * (body + click));
        });

        if (pattern.offbeat > 0.0)
        {
            const double hatTime = time + pattern.offbeat * period + (pattern.jitterSeconds > 0.0 ? jitter(random) : 0.0);
            float previous = 0.0f;
            AddEvent(signal, hatTime, 0.08, [&previous, &noise, &random](double t) {
                // First difference of white noise: a crude high-pass.
                const float white = noise(random);
                const float hat = (white - previous) * 0.5f;
                previous = white;
                return static_cast<float>(0.22 * hat * std::exp(-t / 0.02));
            });
        }
    }
}

/** @brief A sustained chord, to put tonal material between the hits. */
void RenderPad(std::vector<float>& signal, double start, double end, std::initializer_list<double> frequencies, float level)
{
    AddEvent(signal, start, end - start, [frequencies, level](double t) {
        double sum = 0.0;
        for (const double frequency : frequencies)
        {
            sum += std::sin(2.0 * kPi * frequency * t);
        }
        return static_cast<float>(level * sum / static_cast<double>(frequencies.size()));
    });
}

struct FrameRecord {
    double time;
    RhythmInfo info;
};

struct RunOptions {
    double fps{60.0};
    double frameJitter{0.0}; //!< Relative random variation of each frame duration.
    float tempoHint{0.0f};
    double latency{0.0}; //!< Output latency compensated by the beat clock, seconds.
    unsigned seed{7};
};

/** @brief Feeds a signal through PCM frame by frame, as ProjectM::RenderFrame() does. */
auto Analyze(const std::vector<float>& signal, const RunOptions& options = {}) -> std::vector<FrameRecord>
{
    PCM pcm;
    if (options.tempoHint > 0.0f)
    {
        pcm.SetRhythmHint(options.tempoHint);
    }
    pcm.SetRhythmLatency(options.latency);

    std::mt19937 random(options.seed);
    std::uniform_real_distribution<double> frameJitter(-options.frameJitter, options.frameJitter);

    std::vector<FrameRecord> frames;
    double time = 0.0;
    size_t fed = 0;
    std::uint32_t frame = 0;
    const double duration = static_cast<double>(signal.size()) / kSampleRate;
    while (true)
    {
        const double dt = (1.0 / options.fps) * (1.0 + frameJitter(random));
        if (time + dt > duration)
        {
            break;
        }
        time += dt;
        const auto until = static_cast<size_t>(time * kSampleRate);
        if (until > fed)
        {
            pcm.Add(signal.data() + fed, 1, until - fed);
            fed = until;
        }
        pcm.UpdateFrameAudioData(dt, frame++);
        pcm.UpdateRhythmAnalysis(dt);
        frames.push_back({time, pcm.GetFrameAudioData().rhythm});
    }
    return frames;
}

/** @brief Times the beat clock wrapped, interpolated between frames. */
auto PredictedBeats(const std::vector<FrameRecord>& frames, double from) -> std::vector<double>
{
    std::vector<double> beats;
    for (size_t index = 1; index < frames.size(); index++)
    {
        const auto& previous = frames[index - 1];
        const auto& current = frames[index];
        if (current.info.beatIndex == previous.info.beatIndex || current.time < from)
        {
            continue;
        }
        // The clock covered (1 - previous phase) + current phase over this frame.
        const double before = 1.0 - static_cast<double>(previous.info.beatPhase);
        const double after = static_cast<double>(current.info.beatPhase);
        const double share = before + after > 0.0 ? before / (before + after) : 1.0;
        beats.push_back(previous.time + share * (current.time - previous.time));
    }
    return beats;
}

/** @brief Signed distance of each predicted beat from the nearest beat of the grid. */
auto PhaseErrors(const std::vector<double>& beats, double gridStart, double bpm) -> std::vector<double>
{
    const double period = 60.0 / bpm;
    std::vector<double> errors;
    for (const double beat : beats)
    {
        const double position = (beat - gridStart) / period;
        errors.push_back((position - std::round(position)) * period);
    }
    return errors;
}

auto MeanAbsolute(const std::vector<double>& values) -> double
{
    double sum = 0.0;
    for (const double value : values)
    {
        sum += std::fabs(value);
    }
    return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
}

auto Trace(const std::vector<FrameRecord>& frames, double step = 0.5) -> std::string
{
    std::ostringstream out;
    double next = 0.0;
    for (const auto& frame : frames)
    {
        if (frame.time >= next)
        {
            out << "t=" << frame.time << " bpm=" << frame.info.bpm << " conf=" << frame.info.confidence
                << " phase=" << frame.info.beatPhase << " beat#=" << frame.info.beatIndex << "\n";
            next += step;
        }
    }
    return out.str();
}

struct TempoCase {
    double bpm;
    double offbeat;
    double jitter;
};

auto operator<<(std::ostream& stream, const TempoCase& tempoCase) -> std::ostream&
{
    return stream << tempoCase.bpm << " BPM, off-beat " << tempoCase.offbeat << ", jitter " << tempoCase.jitter * 1000.0 << " ms";
}

class RhythmTempoTest : public ::testing::TestWithParam<TempoCase>
{
};

} // namespace

TEST_P(RhythmTempoTest, LocksTempoAndPhaseAfterWarmup)
{
    const auto& tempoCase = GetParam();
    constexpr double duration = 20.0;
    constexpr double warmup = 4.0;
    constexpr double firstBeat = 0.137;

    std::mt19937 random(static_cast<unsigned>(tempoCase.bpm * 10));
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPad(signal, 0.0, duration, {220.0, 277.2, 329.6}, 0.05f);
    RenderPattern(signal, {tempoCase.bpm, firstBeat, duration, tempoCase.offbeat, tempoCase.jitter, false}, random);

    const auto frames = Analyze(signal);

    int confident = 0;
    int evaluated = 0;
    double worstBpmError = 0.0;
    for (const auto& frame : frames)
    {
        if (frame.time < warmup)
        {
            continue;
        }
        evaluated++;
        if (frame.info.confidence >= RhythmAnalyzer::ConfidenceThreshold)
        {
            confident++;
            worstBpmError = std::max(worstBpmError, std::fabs(static_cast<double>(frame.info.bpm) - tempoCase.bpm));
        }
    }

    EXPECT_EQ(confident, evaluated) << "not confident on every frame after the warm-up\n"
                                    << Trace(frames);
    EXPECT_LE(worstBpmError, 1.0) << Trace(frames);

    const auto errors = PhaseErrors(PredictedBeats(frames, warmup), firstBeat, tempoCase.bpm);
    ASSERT_GE(errors.size(), static_cast<size_t>((duration - warmup) * tempoCase.bpm / 60.0) - 1);
    double meanSigned = 0.0;
    for (const double error : errors)
    {
        meanSigned += error;
    }
    meanSigned /= static_cast<double>(errors.size());
    RecordProperty("mean_abs_phase_error_ms", std::to_string(MeanAbsolute(errors) * 1000.0));
    RecordProperty("mean_phase_error_ms", std::to_string(meanSigned * 1000.0));
    RecordProperty("worst_bpm_error", std::to_string(worstBpmError));
    EXPECT_LT(MeanAbsolute(errors), 0.020) << Trace(frames);
    for (const double error : errors)
    {
        EXPECT_LT(std::fabs(error), 0.040);
    }
}

INSTANTIATE_TEST_SUITE_P(ClickTracks, RhythmTempoTest,
                         ::testing::Values(TempoCase{90.0, 0.0, 0.0},
                                           TempoCase{120.0, 0.0, 0.0},
                                           TempoCase{128.0, 0.0, 0.0},
                                           TempoCase{174.0, 0.0, 0.0},
                                           // Swung off-beat hats and +-5 ms (1 sigma) timing jitter on every hit.
                                           TempoCase{90.0, 0.64, 0.005},
                                           TempoCase{120.0, 0.62, 0.005},
                                           TempoCase{128.0, 0.5, 0.005},
                                           TempoCase{174.0, 0.6, 0.005}));

/**
 * Output latency: the listener hears the audio @c latency after it is analyzed, so the beat
 * the clock reports (and every beat and bar event) must land that much after the beat in the
 * signal, within one frame.
 */
class RhythmLatencyTest : public ::testing::TestWithParam<double>
{
};

TEST_P(RhythmLatencyTest, BeatEventsLandOnTheAudibleBeat)
{
    const double bpm = GetParam();
    constexpr double duration = 16.0;
    constexpr double warmup = 5.0;
    constexpr double firstBeat = 0.137;
    constexpr double latency = 0.085;
    constexpr double fps = 60.0;

    std::mt19937 random(static_cast<unsigned>(bpm));
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPattern(signal, {bpm, firstBeat, duration, 0.0, 0.0, true}, random);

    RunOptions options;
    options.latency = latency;
    const auto frames = Analyze(signal, options);

    const auto errors = PhaseErrors(PredictedBeats(frames, warmup), firstBeat + latency, bpm);
    ASSERT_GE(errors.size(), static_cast<size_t>((duration - warmup) * bpm / 60.0) - 1);
    EXPECT_LT(MeanAbsolute(errors), 0.010) << Trace(frames);

    // Every beat event is on the frame nearest the audible beat, give or take one frame.
    const double period = 60.0 / bpm;
    int events = 0;
    for (const auto& frame : frames)
    {
        if (frame.time < warmup || !frame.info.beat)
        {
            continue;
        }
        events++;
        const double position = (frame.time - firstBeat - latency) / period;
        const double error = (position - std::round(position)) * period;
        EXPECT_LE(std::fabs(error), 1.5 / fps) << "beat event at " << frame.time;
    }
    EXPECT_GE(events, static_cast<int>((duration - warmup) * bpm / 60.0) - 1);
}

INSTANTIATE_TEST_SUITE_P(ClickTracks, RhythmLatencyTest, ::testing::Values(120.0, 128.0, 174.0));

TEST(RhythmAnalyzer, LatencyIsClampedAndDefaultsToZero)
{
    RhythmAnalyzer analyzer;
    EXPECT_EQ(analyzer.OutputLatency(), 0.0);
    analyzer.SetOutputLatency(5.0);
    EXPECT_EQ(analyzer.OutputLatency(), 1.0);
    analyzer.SetOutputLatency(-1.0);
    EXPECT_EQ(analyzer.OutputLatency(), 0.0);
}

TEST(RhythmAnalyzer, ConvergesAfterTempoChange)
{
    constexpr double duration = 24.0;
    constexpr double change = 10.0;

    std::mt19937 random(3);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPad(signal, 0.0, duration, {196.0, 246.9, 293.7}, 0.05f);
    RenderPattern(signal, {120.0, 0.137, change, 0.5, 0.003, false}, random);
    RenderPattern(signal, {140.0, change + 0.05, duration, 0.5, 0.003, false}, random);

    const auto frames = Analyze(signal);

    double converged = -1.0;
    for (const auto& frame : frames)
    {
        const bool locked = std::fabs(static_cast<double>(frame.info.bpm) - 140.0) <= 1.0;
        if (frame.time >= change && locked && converged < 0.0)
        {
            converged = frame.time;
        }
        else if (!locked)
        {
            converged = -1.0;
        }
    }
    ASSERT_GE(converged, change) << Trace(frames);
    EXPECT_LT(converged - change, 4.0) << Trace(frames);

    const auto errors = PhaseErrors(PredictedBeats(frames, change + 4.0), change + 0.05, 140.0);
    EXPECT_LT(MeanAbsolute(errors), 0.020) << Trace(frames);
}

TEST(RhythmAnalyzer, SilenceHasNoConfidenceAndNoTempo)
{
    std::vector<float> signal(static_cast<size_t>(10.0 * kSampleRate), 0.0f);
    const auto frames = Analyze(signal);
    for (const auto& frame : frames)
    {
        EXPECT_EQ(frame.info.bpm, 0.0f);
        EXPECT_LT(frame.info.confidence, 0.01f);
        EXPECT_FALSE(frame.info.beat);
        EXPECT_EQ(frame.info.beatPulse, 0.0f);
        EXPECT_EQ(frame.info.onset, 0.0f);
        EXPECT_EQ(frame.info.rms, 0.0f);
    }
}

TEST(RhythmAnalyzer, ConfidenceDropsWhenMusicStops)
{
    constexpr double musicEnd = 10.0;
    constexpr double duration = 16.0;

    std::mt19937 random(5);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPattern(signal, {125.0, 0.1, musicEnd, 0.5, 0.0, false}, random);

    const auto frames = Analyze(signal);
    for (const auto& frame : frames)
    {
        if (frame.time > musicEnd - 1.0 && frame.time < musicEnd)
        {
            EXPECT_GE(frame.info.confidence, RhythmAnalyzer::ConfidenceThreshold);
        }
        if (frame.time >= musicEnd + 1.5)
        {
            EXPECT_EQ(frame.info.bpm, 0.0f) << "at t=" << frame.time;
            EXPECT_FALSE(frame.info.beat);
        }
        if (frame.time >= musicEnd + 5.0)
        {
            EXPECT_LT(frame.info.confidence, 0.05f) << "at t=" << frame.time;
        }
    }
}

TEST(RhythmAnalyzer, IndependentOfFrameRate)
{
    constexpr double duration = 16.0;
    constexpr double bpm = 128.0;
    constexpr double firstBeat = 0.21;

    std::mt19937 random(11);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPad(signal, 0.0, duration, {220.0, 261.6, 329.6}, 0.05f);
    RenderPattern(signal, {bpm, firstBeat, duration, 0.5, 0.004, false}, random);

    struct Rate {
        double fps;
        double jitter;
    };
    for (const Rate rate : {Rate{30.0, 0.0}, Rate{144.0, 0.0}, Rate{60.0, 0.3}})
    {
        RunOptions options;
        options.fps = rate.fps;
        options.frameJitter = rate.jitter;
        const auto frames = Analyze(signal, options);

        double worstBpmError = 0.0;
        for (const auto& frame : frames)
        {
            if (frame.time >= 4.0)
            {
                EXPECT_GE(frame.info.confidence, RhythmAnalyzer::ConfidenceThreshold) << rate.fps << " fps";
                worstBpmError = std::max(worstBpmError, std::fabs(static_cast<double>(frame.info.bpm) - bpm));
            }
        }
        EXPECT_LE(worstBpmError, 1.0) << rate.fps << " fps, jitter " << rate.jitter;

        const auto errors = PhaseErrors(PredictedBeats(frames, 4.0), firstBeat, bpm);
        EXPECT_LT(MeanAbsolute(errors), 0.020) << rate.fps << " fps, jitter " << rate.jitter << "\n"
                                               << Trace(frames);
    }
}

TEST(RhythmAnalyzer, TempoHintOverridesEstimate)
{
    constexpr double duration = 12.0;
    constexpr double firstBeat = 0.3;

    std::mt19937 random(13);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPattern(signal, {100.0, firstBeat, duration, 0.0, 0.0, false}, random);

    RunOptions options;
    options.tempoHint = 100.0f;
    const auto frames = Analyze(signal, options);
    for (const auto& frame : frames)
    {
        EXPECT_EQ(frame.info.bpm, 100.0f);
        EXPECT_EQ(frame.info.confidence, 1.0f);
    }

    // The hint fixes the tempo; the phase still locks to the audio.
    const auto errors = PhaseErrors(PredictedBeats(frames, 4.0), firstBeat, 100.0);
    EXPECT_LT(MeanAbsolute(errors), 0.020) << Trace(frames);
}

TEST(RhythmAnalyzer, HintCanBeCleared)
{
    PCM pcm;
    pcm.SetRhythmHint(97.0f);
    EXPECT_EQ(pcm.RhythmHint(), 97.0f);
    pcm.SetRhythmHint(0.0f);
    EXPECT_EQ(pcm.RhythmHint(), 0.0f);
    pcm.SetRhythmHint(-5.0f);
    EXPECT_EQ(pcm.RhythmHint(), 0.0f);
}

TEST(RhythmAnalyzer, BeatPulseFiresOnBeatFramesAndDecays)
{
    constexpr double duration = 10.0;
    std::mt19937 random(17);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPattern(signal, {120.0, 0.1, duration, 0.0, 0.0, false}, random);

    const auto frames = Analyze(signal);
    int beats = 0;
    for (size_t index = 1; index < frames.size(); index++)
    {
        const auto& frame = frames[index];
        if (frame.info.beat)
        {
            beats++;
            EXPECT_EQ(frame.info.beatPulse, 1.0f);
            EXPECT_GT(frame.info.beatIndex, frames[index - 1].info.beatIndex);
        }
        else if (frame.time > 4.0)
        {
            EXPECT_LT(frame.info.beatPulse, frames[index - 1].info.beatPulse + 1e-6f);
        }
        EXPECT_GE(frame.info.beatPhase, 0.0f);
        EXPECT_LT(frame.info.beatPhase, 1.0f);
        EXPECT_GE(frame.info.barPhase, 0.0f);
        EXPECT_LT(frame.info.barPhase, 1.0f);
    }
    // ~2 beats a second once confident.
    EXPECT_GE(beats, 14);
    EXPECT_LE(beats, 20);
}

TEST(RhythmAnalyzer, FindsAccentedDownbeat)
{
    constexpr double duration = 24.0;
    constexpr double firstBeat = 0.25;
    constexpr double bpm = 120.0;

    std::mt19937 random(19);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPattern(signal, {bpm, firstBeat, duration, 0.5, 0.0, true}, random);

    const auto frames = Analyze(signal);

    // Bars start on beats 0, 4, 8, ... of the pattern, the accented ones.
    int bars = 0;
    int onDownbeat = 0;
    const double period = 60.0 / bpm;
    for (const auto& frame : frames)
    {
        if (frame.time < 12.0 || !frame.info.bar)
        {
            continue;
        }
        bars++;
        const double beatTime = frame.time - static_cast<double>(frame.info.beatPhase) * period;
        const auto beat = static_cast<long>(std::lround((beatTime - firstBeat) / period));
        if (beat % 4 == 0)
        {
            onDownbeat++;
        }
    }
    EXPECT_GE(bars, 5);
    EXPECT_EQ(onDownbeat, bars);
}

TEST(RhythmAnalyzer, DetectsSectionChange)
{
    constexpr double change = 30.0;
    constexpr double duration = 60.0;

    std::mt19937 random(23);
    std::vector<float> signal(static_cast<size_t>(duration * kSampleRate), 0.0f);
    // Verse: low pad, kick only. Chorus: bright pad, kick and hats.
    RenderPad(signal, 0.0, change, {110.0, 138.6, 164.8}, 0.12f);
    RenderPattern(signal, {124.0, 0.2, change, 0.0, 0.002, false}, random);
    RenderPad(signal, change, duration, {880.0, 1108.7, 1318.5, 1760.0}, 0.12f);
    RenderPattern(signal, {124.0, change + 0.2, duration, 0.5, 0.002, false}, random);

    const auto frames = Analyze(signal);

    std::vector<double> changes;
    int lastSection = 0;
    for (const auto& frame : frames)
    {
        if (frame.info.sectionChanged)
        {
            changes.push_back(frame.time);
            EXPECT_EQ(frame.info.section, lastSection + 1);
        }
        lastSection = frame.info.section;
    }
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_GT(changes[0], change);
    EXPECT_LT(changes[0], change + 4.0);
}

TEST(RhythmAnalyzer, DescriptorsTrackSpectralShape)
{
    constexpr double duration = 2.0;
    std::vector<float> tone(static_cast<size_t>(duration * kSampleRate), 0.0f);
    RenderPad(tone, 0.0, duration, {440.0}, 0.5f);

    std::vector<float> noise(static_cast<size_t>(duration * kSampleRate), 0.0f);
    std::mt19937 random(29);
    std::uniform_real_distribution<float> white(-0.5f, 0.5f);
    for (auto& sample : noise)
    {
        sample = white(random);
    }

    const auto toneInfo = Analyze(tone).back().info;
    const auto noiseInfo = Analyze(noise).back().info;

    EXPECT_LT(toneInfo.flatness, 0.1f);
    EXPECT_GT(noiseInfo.flatness, 0.3f);
    EXPECT_LT(toneInfo.centroid, noiseInfo.centroid);
    EXPECT_NEAR(toneInfo.rms, 0.5f / std::sqrt(2.0f), 0.02f);
    EXPECT_NEAR(noiseInfo.rms, 0.5f / std::sqrt(3.0f), 0.03f);
    for (const auto& info : {toneInfo, noiseInfo})
    {
        EXPECT_GE(info.centroid, 0.0f);
        EXPECT_LE(info.centroid, 1.0f);
        EXPECT_GE(info.onset, 0.0f);
        EXPECT_LE(info.onset, 1.0f);
    }
}

// ---- Host transport (projectm_set_rhythm_transport) ----------------------------------------

namespace {

/** @brief One frame of a transport-driven analyzer: set the position (if any), then update. */
auto TransportFrame(RhythmAnalyzer& analyzer, double dt, const RhythmAnalyzer::Transport* transport) -> RhythmInfo
{
    if (transport != nullptr)
    {
        analyzer.SetTransport(*transport);
    }
    analyzer.Update(nullptr, 0, dt);
    return analyzer.Info();
}

auto Playing(double bpm, double position, double barStart = 0.0, int beatsPerBar = 4) -> RhythmAnalyzer::Transport
{
    RhythmAnalyzer::Transport transport;
    transport.bpm = bpm;
    transport.beatPosition = position;
    transport.barStart = barStart;
    transport.beatsPerBar = beatsPerBar;
    transport.playing = true;
    return transport;
}

} // namespace

// A host that sends its play head every frame gets exactly its beat grid back: one beat event
// on the frame each integer beat is crossed, bars every four beats from bar_start.
TEST(RhythmAnalyzerTransport, FollowsTheHostBeatGrid)
{
    constexpr double bpm = 128.0;
    constexpr double fps = 60.0;
    RhythmAnalyzer analyzer;
    EXPECT_FALSE(analyzer.HasTransport());

    int beats = 0;
    int bars = 0;
    double previous = 0.0;
    for (int frame = 0; frame <= 600; frame++)
    {
        const double position = frame / fps * bpm / 60.0;
        const auto transport = Playing(bpm, position);
        const auto info = TransportFrame(analyzer, 1.0 / fps, &transport);
        ASSERT_TRUE(analyzer.HasTransport());

        EXPECT_EQ(info.bpm, static_cast<float>(bpm));
        EXPECT_EQ(info.confidence, 1.0f);
        EXPECT_EQ(info.beatIndex, static_cast<std::uint64_t>(std::floor(position))) << "frame " << frame;
        EXPECT_NEAR(info.beatPhase, position - std::floor(position), 1e-5) << "frame " << frame;
        const bool crossed = frame > 0 && std::floor(position) > std::floor(previous);
        EXPECT_EQ(info.beat, crossed) << "frame " << frame << " position " << position;
        if (info.beat)
        {
            beats++;
            EXPECT_EQ(info.bar, info.beatIndex % 4 == 0) << "beat " << info.beatIndex;
        }
        bars += info.bar ? 1 : 0;
        const double barPosition = std::fmod(position, 4.0);
        EXPECT_NEAR(info.barPhase, barPosition / 4.0, 1e-5) << "frame " << frame;
        previous = position;
    }
    // 10 s at 128 BPM: beats 1..21.
    EXPECT_EQ(beats, 21);
    EXPECT_EQ(bars, 5);
}

// Between calls the clock runs at the transport tempo from the last position.
TEST(RhythmAnalyzerTransport, RunsAtTheTempoBetweenCalls)
{
    RhythmAnalyzer analyzer;
    const auto transport = Playing(120.0, 0.0);
    TransportFrame(analyzer, 0.0, &transport);
    int beats = 0;
    for (int frame = 1; frame <= 306; frame++)
    {
        const auto info = TransportFrame(analyzer, 1.0 / 60.0, nullptr);
        beats += info.beat ? 1 : 0;
        if (frame == 306)
        {
            EXPECT_EQ(info.beatIndex, 10U);
            EXPECT_NEAR(info.beatPhase, 0.2, 1e-5);
        }
    }
    EXPECT_EQ(beats, 10);
}

// Scrubbing back (or jumping ahead) lands on the new position without a beat event, and the
// next integer after it is reported as usual.
TEST(RhythmAnalyzerTransport, ScrubbingMovesTheClockWithoutABeat)
{
    RhythmAnalyzer analyzer;
    for (int frame = 0; frame <= 60; frame++)
    {
        const auto transport = Playing(120.0, 10.0 + frame / 30.0);
        TransportFrame(analyzer, 1.0 / 60.0, &transport);
    }
    EXPECT_EQ(analyzer.Info().beatIndex, 12U);

    auto back = Playing(120.0, 2.6);
    auto info = TransportFrame(analyzer, 1.0 / 60.0, &back);
    EXPECT_FALSE(info.beat);
    EXPECT_EQ(info.beatIndex, 2U);
    EXPECT_NEAR(info.beatPhase, 0.6, 1e-5);

    int beatsAfterScrub = 0;
    std::uint64_t firstBeat = 0;
    for (int frame = 1; frame <= 15; frame++)
    {
        const auto transport = Playing(120.0, 2.6 + frame / 30.0);
        info = TransportFrame(analyzer, 1.0 / 60.0, &transport);
        if (info.beat && beatsAfterScrub++ == 0)
        {
            firstBeat = info.beatIndex;
        }
    }
    EXPECT_EQ(beatsAfterScrub, 1);
    EXPECT_EQ(firstBeat, 3U);

    auto ahead = Playing(120.0, 40.5);
    info = TransportFrame(analyzer, 1.0 / 60.0, &ahead);
    EXPECT_FALSE(info.beat) << "a locate forwards is not a beat";
    EXPECT_EQ(info.beatIndex, 40U);
}

// A host position that wobbles back a little across a beat (audio block vs frame timing) must
// not report that beat twice.
TEST(RhythmAnalyzerTransport, JitterAroundABeatReportsItOnce)
{
    RhythmAnalyzer analyzer;
    const double positions[] = {3.90, 3.97, 4.02, 3.99, 4.04, 4.08, 4.12};
    int beats = 0;
    for (const double position : positions)
    {
        const auto transport = Playing(120.0, position);
        beats += TransportFrame(analyzer, 1.0 / 60.0, &transport).beat ? 1 : 0;
    }
    EXPECT_EQ(beats, 1);
}

TEST(RhythmAnalyzerTransport, StoppedTransportHolds)
{
    RhythmAnalyzer analyzer;
    auto transport = Playing(140.0, 7.25);
    transport.playing = false;
    for (int frame = 0; frame < 120; frame++)
    {
        const auto info = TransportFrame(analyzer, 1.0 / 60.0, frame == 0 ? &transport : nullptr);
        EXPECT_FALSE(info.beat);
        EXPECT_EQ(info.beatIndex, 7U);
        EXPECT_NEAR(info.beatPhase, 0.25, 1e-6);
    }
}

TEST(RhythmAnalyzerTransport, BarsFollowTheTimeSignatureAndBarStart)
{
    // 3/4 with the bar starting on beat 1 (a pickup beat at 0).
    RhythmAnalyzer analyzer;
    std::vector<std::uint64_t> barBeats;
    for (int frame = 0; frame <= 600; frame++)
    {
        const auto transport = Playing(120.0, frame / 30.0, 1.0, 3);
        const auto info = TransportFrame(analyzer, 1.0 / 60.0, &transport);
        if (info.bar)
        {
            barBeats.push_back(info.beatIndex);
        }
        const double position = frame / 30.0;
        const double barPosition = std::fmod(position - 1.0 + 3.0, 3.0);
        EXPECT_NEAR(info.barPhase, barPosition / 3.0, 1e-5) << "frame " << frame;
    }
    const std::vector<std::uint64_t> expected{1, 4, 7, 10, 13, 16, 19};
    EXPECT_EQ(barBeats, expected);
}

TEST(RhythmAnalyzerTransport, CountInHoldsAtBeatZero)
{
    RhythmAnalyzer analyzer;
    int beats = 0;
    for (int frame = 0; frame <= 90; frame++)
    {
        const double position = -2.0 + frame / 30.0;
        const auto transport = Playing(120.0, position);
        const auto info = TransportFrame(analyzer, 1.0 / 60.0, &transport);
        if (position < 0.0)
        {
            EXPECT_EQ(info.beatIndex, 0U);
            EXPECT_EQ(info.beatPhase, 0.0f);
        }
        beats += info.beat ? 1 : 0;
    }
    // Beat 0 is crossed on the way up from the count-in, then 1 at position 1.
    EXPECT_EQ(beats, 2);
}

TEST(RhythmAnalyzerTransport, ClearingContinuesFromTheTransportClock)
{
    RhythmAnalyzer analyzer;
    analyzer.SetTempoHint(90.0f);
    const auto transport = Playing(150.0, 33.5);
    auto info = TransportFrame(analyzer, 1.0 / 60.0, &transport);
    EXPECT_EQ(info.bpm, 150.0f) << "the transport wins over the hint";
    EXPECT_EQ(info.beatIndex, 33U);

    analyzer.ClearTransport();
    EXPECT_FALSE(analyzer.HasTransport());
    info = TransportFrame(analyzer, 1.0 / 60.0, nullptr);
    EXPECT_EQ(info.bpm, 90.0f) << "the hint applies again";
    EXPECT_GE(info.beatIndex, 33U) << "the clock continues, it does not restart";

    // Reset() keeps a transport that is still set.
    analyzer.SetTransport(transport);
    analyzer.Reset();
    EXPECT_TRUE(analyzer.HasTransport());
    info = TransportFrame(analyzer, 1.0 / 60.0, nullptr);
    EXPECT_EQ(info.beatIndex, 33U);
}

TEST(RhythmAnalyzerTransport, InvalidValuesAreSanitized)
{
    RhythmAnalyzer analyzer;
    RhythmAnalyzer::Transport transport;
    transport.bpm = std::numeric_limits<double>::quiet_NaN();
    transport.beatPosition = std::numeric_limits<double>::infinity();
    transport.barStart = -std::numeric_limits<double>::infinity();
    transport.beatsPerBar = 0;
    const auto info = TransportFrame(analyzer, 1.0 / 60.0, &transport);
    EXPECT_EQ(info.bpm, 120.0f);
    EXPECT_EQ(info.beatIndex, 0U);
    EXPECT_GE(info.barPhase, 0.0f);
    EXPECT_LT(info.barPhase, 1.0f);
}
