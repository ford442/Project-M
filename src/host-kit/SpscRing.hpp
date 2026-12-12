/**
 * @file SpscRing.hpp
 * @brief A lock-free single-producer, single-consumer ring of stereo float frames.
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace libprojectM {
namespace HostKit {

/**
 * One thread writes, one thread reads; neither blocks or allocates. The indices count frames
 * forever (64 bits do not wrap in practice), the producer publishes with release and the
 * consumer reads with acquire, so the samples written before a publish are visible after it.
 */
class SpscStereoRing
{
public:
    explicit SpscStereoRing(size_t minimumFrames)
    {
        while (m_capacity < minimumFrames)
        {
            m_capacity *= 2;
        }
        m_samples.assign(m_capacity * 2, 0.0f);
    }

    auto Capacity() const -> size_t
    {
        return m_capacity;
    }

    /** @brief Producer: writes up to @a frames; returns how many fit. */
    auto Write(const float* stereo, size_t frames) -> size_t
    {
        const uint64_t head = m_head.load(std::memory_order_relaxed);
        const uint64_t tail = m_tail.load(std::memory_order_acquire);
        const size_t space = m_capacity - static_cast<size_t>(head - tail);
        const size_t count = std::min(frames, space);
        CopyIn(head, stereo, count);
        m_head.store(head + count, std::memory_order_release);
        return count;
    }

    /** @brief Consumer: frames available to read. Also safe as an estimate from other threads. */
    auto Available() const -> size_t
    {
        const uint64_t head = m_head.load(std::memory_order_acquire);
        const uint64_t tail = m_tail.load(std::memory_order_acquire);
        return static_cast<size_t>(head - tail);
    }

    /** @brief Consumer: reads up to @a frames; returns how many were read. */
    auto Read(float* stereo, size_t frames) -> size_t
    {
        const uint64_t tail = m_tail.load(std::memory_order_relaxed);
        const uint64_t head = m_head.load(std::memory_order_acquire);
        const size_t count = std::min(frames, static_cast<size_t>(head - tail));
        CopyOut(tail, stereo, count);
        m_tail.store(tail + count, std::memory_order_release);
        return count;
    }

private:
    void CopyIn(uint64_t position, const float* stereo, size_t frames)
    {
        const size_t start = static_cast<size_t>(position % m_capacity);
        const size_t first = std::min(frames, m_capacity - start);
        std::memcpy(&m_samples[start * 2], stereo, first * 2 * sizeof(float));
        std::memcpy(m_samples.data(), stereo + first * 2, (frames - first) * 2 * sizeof(float));
    }

    void CopyOut(uint64_t position, float* stereo, size_t frames) const
    {
        const size_t start = static_cast<size_t>(position % m_capacity);
        const size_t first = std::min(frames, m_capacity - start);
        std::memcpy(stereo, &m_samples[start * 2], first * 2 * sizeof(float));
        std::memcpy(stereo + first * 2, m_samples.data(), (frames - first) * 2 * sizeof(float));
    }

    size_t m_capacity{1024};
    std::vector<float> m_samples;
    alignas(64) std::atomic<uint64_t> m_head{0}; //!< Frames written. Producer-owned.
    alignas(64) std::atomic<uint64_t> m_tail{0}; //!< Frames read. Consumer-owned.
};

} // namespace HostKit
} // namespace libprojectM
