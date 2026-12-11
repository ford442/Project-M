/**
 * @file Resampler.hpp
 * @brief Streaming stereo sample-rate converter: a windowed-sinc polyphase filter.
 *
 * The kernel is a Kaiser-windowed sinc (beta 8.6, about -86 dB stop band) sampled at
 * PhaseCount fractional positions; between two tabulated phases the coefficients are
 * interpolated linearly. The cut-off sits half a transition band below the lower of the two
 * Nyquist frequencies, so nothing above the output's Nyquist frequency folds back. When
 * downsampling, the kernel is stretched by the rate ratio (more taps), so the transition
 * band keeps the same width in output terms. Equal rates bypass the filter.
 *
 * Process() never allocates: every buffer is sized in the constructor for MaxInputFrames.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace libprojectM {
namespace HostKit {

class Resampler
{
public:
    static constexpr int PhaseCount = 512;        //!< Tabulated fractional positions per input sample.
    static constexpr int HalfTaps = 32;           //!< Kernel half-width in samples of the lower rate.
    static constexpr size_t MaxInputFrames = 512; //!< Largest block Process() accepts.

    Resampler(uint32_t inputRate, uint32_t outputRate);

    /**
     * @brief Upper bound of the frames Process() writes for MaxInputFrames input frames.
     */
    auto MaxOutputFrames() const -> size_t;

    /**
     * @brief Converts @a frames stereo input frames (interleaved L, R).
     * @param output Receives at most MaxOutputFrames() stereo frames.
     * @return The number of stereo frames written.
     */
    auto Process(const float* input, size_t frames, float* output) -> size_t;

    /**
     * @brief Output frames produced per input frame.
     */
    auto Ratio() const -> double;

    /**
     * @brief Delay of the filter in output frames (the kernel's half-width).
     */
    auto LatencyFrames() const -> double;

private:
    auto Coefficient(double x) const -> double;

    uint32_t m_inputRate;
    uint32_t m_outputRate;
    bool m_bypass;
    double m_step;                //!< Input frames per output frame.
    int m_halfTaps{0};            //!< Kernel half-width in input frames.
    int m_taps{0};                //!< 2 * m_halfTaps.
    double m_cutoff{0.0};         //!< Cut-off in cycles per input sample.
    std::vector<float> m_table;   //!< (PhaseCount + 1) rows of m_taps coefficients.
    std::vector<float> m_history; //!< Interleaved stereo input not consumed yet.
    size_t m_historyFrames{0};
    double m_position{0.0}; //!< Next output time, in input frames from the start of m_history.
};

} // namespace HostKit
} // namespace libprojectM
