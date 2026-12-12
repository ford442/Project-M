/**
 * @file HostKitTransport.cpp
 * @brief projectm_host_transport_*(): the host's play head from the audio thread to the frame.
 */
#include <projectM-4/host_kit.h>
#include <projectM-4/rhythm.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace {

enum class Mode : int
{
    Unpublished = 0,
    None = 1,
    Tempo = 2,
    Transport = 3
};

struct Snapshot {
    Mode mode{Mode::Unpublished};
    double bpm{0.0};
    double position{0.0};
    double barStart{0.0};
    double timestamp{0.0};
    uint32_t beatsPerBar{4};
    bool playing{false};
    float tempo{0.0f};
};

constexpr double kMaxExtrapolationSeconds = 1.0;
constexpr int kSnapshotAttempts = 64;

} // namespace

/**
 * A sequence lock: the producer makes the counter odd, writes, makes it even again; the
 * reader retries while the counter is odd or changed under it. Every field is an atomic, so
 * a torn read is never undefined behaviour, only retried. One producer at a time.
 */
struct projectm_host_transport {
    std::atomic<uint32_t> sequence{0};
    std::atomic<int> mode{static_cast<int>(Mode::Unpublished)};
    std::atomic<double> bpm{0.0};
    std::atomic<double> position{0.0};
    std::atomic<double> barStart{0.0};
    std::atomic<double> timestamp{0.0};
    std::atomic<uint32_t> beatsPerBar{4};
    std::atomic<bool> playing{false};
    std::atomic<float> tempo{0.0f};

    // Render-thread state.
    Snapshot last; //!< The last consistent snapshot read.
    Mode appliedMode{Mode::Unpublished};
    float appliedTempo{0.0f};

    template<typename Write>
    void Publish(Write&& write)
    {
        const uint32_t start = sequence.load(std::memory_order_relaxed);
        sequence.store(start + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        write();
        sequence.store(start + 2, std::memory_order_release);
    }

    auto Read() -> Snapshot
    {
        for (int attempt = 0; attempt < kSnapshotAttempts; attempt++)
        {
            const uint32_t before = sequence.load(std::memory_order_acquire);
            if ((before & 1U) != 0)
            {
                continue;
            }
            Snapshot snapshot;
            snapshot.mode = static_cast<Mode>(mode.load(std::memory_order_relaxed));
            snapshot.bpm = bpm.load(std::memory_order_relaxed);
            snapshot.position = position.load(std::memory_order_relaxed);
            snapshot.barStart = barStart.load(std::memory_order_relaxed);
            snapshot.timestamp = timestamp.load(std::memory_order_relaxed);
            snapshot.beatsPerBar = beatsPerBar.load(std::memory_order_relaxed);
            snapshot.playing = playing.load(std::memory_order_relaxed);
            snapshot.tempo = tempo.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence.load(std::memory_order_relaxed) == before)
            {
                last = snapshot;
                break;
            }
        }
        // A producer stuck mid-write (preempted) costs one frame of staleness, not a wait.
        return last;
    }
};

projectm_host_transport* projectm_host_transport_create(void)
{
    try
    {
        return new projectm_host_transport();
    }
    catch (...)
    {
        return nullptr;
    }
}

void projectm_host_transport_destroy(projectm_host_transport* transport)
{
    delete transport;
}

void projectm_host_transport_publish(projectm_host_transport* transport, double bpm, double beat_position,
                                     double bar_start, uint32_t beats_per_bar, bool playing, double timestamp)
{
    if (transport == nullptr)
    {
        return;
    }
    transport->Publish([&] {
        transport->mode.store(static_cast<int>(Mode::Transport), std::memory_order_relaxed);
        transport->bpm.store(bpm, std::memory_order_relaxed);
        transport->position.store(beat_position, std::memory_order_relaxed);
        transport->barStart.store(bar_start, std::memory_order_relaxed);
        transport->timestamp.store(timestamp, std::memory_order_relaxed);
        transport->beatsPerBar.store(beats_per_bar, std::memory_order_relaxed);
        transport->playing.store(playing, std::memory_order_relaxed);
    });
}

void projectm_host_transport_publish_tempo(projectm_host_transport* transport, float bpm)
{
    if (transport == nullptr)
    {
        return;
    }
    transport->Publish([&] {
        transport->mode.store(static_cast<int>(Mode::Tempo), std::memory_order_relaxed);
        transport->tempo.store(std::isfinite(bpm) && bpm > 0.0f ? bpm : 0.0f, std::memory_order_relaxed);
    });
}

void projectm_host_transport_publish_none(projectm_host_transport* transport)
{
    if (transport == nullptr)
    {
        return;
    }
    transport->Publish([&] {
        transport->mode.store(static_cast<int>(Mode::None), std::memory_order_relaxed);
    });
}

bool projectm_host_transport_apply(projectm_host_transport* transport, projectm_handle instance, double now)
{
    if (transport == nullptr || instance == nullptr)
    {
        return false;
    }
    const Snapshot snapshot = transport->Read();
    switch (snapshot.mode)
    {
        case Mode::Unpublished:
            return false;

        case Mode::None:
            if (transport->appliedMode != Mode::None)
            {
                projectm_set_rhythm_transport(instance, nullptr);
                projectm_set_rhythm_hint(instance, 0.0f);
            }
            break;

        case Mode::Tempo:
            if (transport->appliedMode != Mode::Tempo || transport->appliedTempo != snapshot.tempo)
            {
                projectm_set_rhythm_transport(instance, nullptr);
                projectm_set_rhythm_hint(instance, snapshot.tempo);
                transport->appliedTempo = snapshot.tempo;
            }
            break;

        case Mode::Transport: {
            projectm_rhythm_transport value{};
            value.struct_size = sizeof(value);
            value.bpm = snapshot.bpm;
            value.beat_position = snapshot.position;
            if (snapshot.playing && std::isfinite(now) && std::isfinite(snapshot.timestamp) && std::isfinite(snapshot.bpm))
            {
                const double elapsed = std::clamp(now - snapshot.timestamp, 0.0, kMaxExtrapolationSeconds);
                value.beat_position += elapsed * snapshot.bpm / 60.0;
            }
            value.bar_start = snapshot.barStart;
            value.beats_per_bar = snapshot.beatsPerBar;
            value.playing = snapshot.playing ? 1 : 0;
            projectm_set_rhythm_transport(instance, &value);
            break;
        }
    }
    transport->appliedMode = snapshot.mode;
    return true;
}

double projectm_host_clock_seconds(void)
{
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}
