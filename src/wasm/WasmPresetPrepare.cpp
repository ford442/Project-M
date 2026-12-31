// WasmPresetPrepare.cpp
//
// Background preset preparation: one prepare thread per WasmHost, fed by the
// playlist's preset-load hook and load_preset_file(), drained by
// render_frame(). See WasmPresetPrepare.hpp for the flow.
#include "WasmPresetPrepare.hpp"

#include "WasmApiBarrier.hpp"
#include "WasmHost.hpp"

#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

static_assert(kWasmPresetPrepareThreads >= kMaxHosts,
              "Every WasmHost runs a prepare thread; PTHREAD_POOL_SIZE must pre-spawn one Worker per host");

// State shared by the host side and the prepare thread. The queue joins the
// thread before it is destroyed, so this never outlives either of them.
struct PresetPrepareQueue::Shared {
    std::mutex mutex;
    // _any: waits on the thread's stop token too, so request_stop() wakes it.
    std::condition_variable_any wake;
    uintptr_t hostHandle = 0;
    uint64_t latestGeneration = 0;                 //!< Generation of the latest Post().
    std::optional<PresetPrepareRequest> pending;   //!< Posted, not yet picked up by the thread.
    std::optional<PresetPrepareRequest> completed; //!< Run, not yet taken by the host.
};

namespace {

// Drops a request; its PreparedJob frees the job.
void FreeRequest(std::optional<PresetPrepareRequest>& request)
{
    request.reset();
}

// A macrotask on the main runtime thread, with no C++ frames below it. The
// host may be gone by now (or its address reused by a new host); activation
// only takes a result the host's own queue holds, so either way this is safe.
void ActivateFromEventLoop(void* hostHandle)
{
    const auto handle = reinterpret_cast<uintptr_t>(hostHandle);
    if (WasmHost* host = HostFromHandle(handle))
    {
        // An engine entry point like any export: page events wait until the
        // activation is done, and an exception is recorded on the host.
        WasmApiDetail::RunGuarded(handle, "ActivatePreparedPreset", [host] { ActivatePreparedPreset(*host); });
    }
}

// Proxied to the main runtime thread by the prepare thread. It must not load
// the preset itself: a main thread blocked on a futex (a contended mutex, an
// OpenMP barrier in the middle of a frame) runs queued proxied calls from
// inside that wait (_emscripten_yield), which would re-enter the engine
// mid-render. So it only schedules a zero-delay timer; render_frame() polls
// too, so a busy render loop picks the result up without waiting for it.
void OnPreparedOnMainThread(void* hostHandle)
{
    emscripten_set_timeout(&ActivateFromEventLoop, 0.0, hostHandle);
}

void PrepareThreadMain(const std::stop_token& stop, PresetPrepareQueue::Shared* shared)
{
    std::unique_lock<std::mutex> lock(shared->mutex);
    while (true)
    {
        shared->wake.wait(lock, stop, [&] { return shared->pending.has_value(); });
        if (stop.stop_requested())
        {
            break;
        }
        if (!shared->pending.has_value())
        {
            continue; // Not reachable after the wait predicate; keeps the access below checked.
        }

        PresetPrepareRequest request = std::move(*shared->pending);
        shared->pending.reset();
        lock.unlock();

        // The expensive part: parse and HLSL-to-GLSL transpile.
        projectm_preset_prepare_run(request.job.get());

        lock.lock();
        if (stop.stop_requested() || request.generation != shared->latestGeneration)
        {
            // Superseded or abandoned while it ran: `request` frees its job here.
            continue;
        }
        FreeRequest(shared->completed);
        shared->completed = std::move(request);

        const uintptr_t hostHandle = shared->hostHandle;
        lock.unlock();
        emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(),
                               &OnPreparedOnMainThread, reinterpret_cast<void*>(hostHandle));
        lock.lock();
    }

    FreeRequest(shared->pending);
    FreeRequest(shared->completed);
}

} // namespace

PresetPrepareQueue::PresetPrepareQueue(uintptr_t hostHandle)
    : m_shared(std::make_unique<Shared>())
{
    m_shared->hostHandle = hostHandle;
    m_thread = std::jthread([shared = m_shared.get()](const std::stop_token& stop) { PrepareThreadMain(stop, shared); });
}

PresetPrepareQueue::~PresetPrepareQueue()
{
    {
        std::lock_guard<std::mutex> lock(m_shared->mutex);
        FreeRequest(m_shared->pending);
        FreeRequest(m_shared->completed);
    }
    // Joined, not detached. A detached thread hands its pooled Worker back only
    // once this (main runtime) thread next yields to the event loop, so a host
    // destroyed and recreated in one JS task needed one Worker more than
    // PTHREAD_POOL_SIZE holds, and the new host's prepare thread never started.
    // Joining from here returns the Worker to the pool synchronously. It waits
    // for a job the thread is running to finish (a transpile cannot be cut
    // short); while it waits this thread still runs proxied calls, so a job
    // that reads the preset file through the main thread completes.
    m_thread.request_stop();
    m_thread.join();
}

uint64_t PresetPrepareQueue::Post(PresetPrepareRequest request)
{
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_shared->mutex);
        generation = ++m_shared->latestGeneration;
        request.generation = generation;
        FreeRequest(m_shared->pending);
        // A completed result is stale now too.
        FreeRequest(m_shared->completed);
        m_shared->pending = std::move(request);
    }
    m_shared->wake.notify_one();
    return generation;
}

std::optional<PresetPrepareRequest> PresetPrepareQueue::TakeCompleted()
{
    std::lock_guard<std::mutex> lock(m_shared->mutex);
    if (!m_shared->completed)
    {
        return std::nullopt;
    }
    if (m_shared->completed->generation != m_shared->latestGeneration)
    {
        FreeRequest(m_shared->completed);
        return std::nullopt;
    }
    std::optional<PresetPrepareRequest> result = std::move(m_shared->completed);
    m_shared->completed.reset();
    return result;
}

void PresetPrepareQueue::DiscardAll()
{
    std::lock_guard<std::mutex> lock(m_shared->mutex);
    ++m_shared->latestGeneration;
    FreeRequest(m_shared->pending);
    FreeRequest(m_shared->completed);
}

// =============================================================================
// Host side
// =============================================================================

// Reads a (MEMFS) file into `contents`. False if it cannot be opened or read.
static bool ReadWholeFile(const char* path, std::string& contents)
{
    FILE* file = fopen(path, "rb");
    if (file == nullptr)
    {
        return false;
    }
    char buffer[16384];
    size_t read = 0;
    while ((read = fread(buffer, 1, sizeof(buffer), file)) > 0)
    {
        contents.append(buffer, read);
    }
    const bool ok = ferror(file) == 0;
    fclose(file);
    return ok;
}

void RequestPresetPrepare(WasmHost& host, const char* path, bool hardCut, std::optional<uint32_t> playlistIndex)
{
    auto& pm = host.appData.projectm_engine;
    if (pm == nullptr || host.presetPrepare == nullptr || path == nullptr)
    {
        return;
    }

    // Phase 4: Reset the "Preset B ready" gate so the transition compositing
    // layer does not start blending before the new preset has been prepared,
    // compiled and linked.
    host.presetBReady = false;
    host.presetReadyFrame = host.renderedFrameCount;
    host.presetSwitchFailed = false;
    // "A preparation is in flight": gates is_preset_ready() and timer-driven
    // switches, but no longer pauses rendering.
    host.appData.loading = EM_TRUE;
    // Readiness is reported for the latest request only. An older switch still
    // waiting on its shader links may complete in the engine before this one is
    // activated, but must not mark the host ready while this one is in flight.
    host.pendingSwitch.reset();

    PresetPrepareRequest request;
    // Captures the render-thread state the preparation needs (texture snapshot,
    // which shaders the transpiled-GLSL cache holds for the armed key). The file
    // is read here, from MEMFS, which takes microseconds: on the prepare thread
    // every FS call is proxied to this thread and waits for its current frame
    // to end, which made a switch take several frames longer. If the read fails
    // the prepare thread opens the file itself and reports the load error.
    std::string contents;
    if (ReadWholeFile(path, contents))
    {
        request.job.reset(projectm_preset_prepare_begin_file_contents(pm, path, contents.data(), contents.size()));
    }
    else
    {
        request.job.reset(projectm_preset_prepare_begin_file(pm, path));
    }
    request.path = path;
    request.hardCut = hardCut;
    request.playlistIndex = playlistIndex;
    request.seed = std::exchange(host.nextPresetSeed, std::nullopt);
    host.presetPrepare->Post(std::move(request));
}

// Marks the host's newest preset as loaded: the state load_preset_callback_done()
// sets for a playlist load, for a load that did not go through the playlist.
static void MarkPresetReady(WasmHost& host)
{
    host.appData.loading = EM_FALSE;
    host.presetBReady = true;
    host.presetReadyFrame = host.renderedFrameCount;
}

// Finishes the host side of a switch the engine has made (or failed to make).
static void CompletePresetSwitch(WasmHost& host, const PendingPresetSwitch& presetSwitch)
{
    const bool deferredSwitch = host.switchRequestDeferred;
    const bool deferredHardCut = host.deferredSwitchHardCut;
    host.switchRequestDeferred = false;

    if (!host.presetSwitchFailed)
    {
        if (presetSwitch.playlistIndex && host.appData.playlist != nullptr)
        {
            load_preset_callback_done(presetSwitch.hardCut, *presetSwitch.playlistIndex, &host);
        }
        else
        {
            MarkPresetReady(host);
        }
        // The switch (GL compile, or the link result) lands in this frame's cost;
        // keep the quality governor from reacting to it.
        host.postLoadGraceFrames = kPostLoadGraceFrames;
        ResetGovernorCounters(host);
    }
    else if (deferredSwitch && host.appData.playlist != nullptr)
    {
        // The engine asked for a switch while this load was in flight and was
        // told to wait. The load failed, so nothing reset its switch timer:
        // honour the request now or automatic switching stops for good.
        projectm_playlist_play_next(host.appData.playlist, deferredHardCut);
    }
}

static void PollPendingSwitchFromEventLoop(void* hostHandle)
{
    const auto handle = reinterpret_cast<uintptr_t>(hostHandle);
    if (WasmHost* host = HostFromHandle(handle))
    {
        host->linkPollScheduled = false;
        WasmApiDetail::RunGuarded(handle, "ActivatePreparedPreset", [host] { ActivatePreparedPreset(*host); });
    }
}

// Completes host.pendingSwitch once the engine has made the switch. The host
// must be bound. While the engine is still waiting on the driver, a short timer
// keeps polling, so a page that waits for is_preset_ready() without rendering
// frames (the golden capture) still sees the switch complete.
static void PollPendingSwitch(WasmHost& host)
{
    if (!host.pendingSwitch)
    {
        return;
    }

    auto& pm = host.appData.projectm_engine;
    if (pm != nullptr && !host.presetSwitchFailed && projectm_poll_pending_preset(pm))
    {
        // Held for the downbeat: only render_frame() can release it (on the downbeat
        // frame itself), and it polls every frame, so no timer is needed.
        if (!host.linkPollScheduled && !projectm_preset_is_held_for_downbeat(pm))
        {
            host.linkPollScheduled = true;
            emscripten_set_timeout(&PollPendingSwitchFromEventLoop, 1.0, reinterpret_cast<void*>(HostHandle(host)));
        }
        return;
    }

    const PendingPresetSwitch presetSwitch = *host.pendingSwitch;
    host.pendingSwitch.reset();
    CompletePresetSwitch(host, presetSwitch);
}

void ActivatePreparedPreset(WasmHost& host)
{
    if (host.presetPrepare == nullptr)
    {
        return;
    }
    // A lost context stays usable as a JS object until the page's
    // "webglcontextlost" handler tears the engine down, a later task. The
    // activation timers (ActivateFromEventLoop, PollPendingSwitchFromEventLoop)
    // can run in between, and so can render_frame(), which has the same check:
    // WebGL's createShader()/createProgram() return null on a lost context, the
    // GL glue then throws a JavaScript TypeError, and a foreign exception
    // unwinding through the C API's catch (...) ends in std::terminate(). The
    // completed result stays queued; once the context is restored, the rebuilt
    // engine's frames pick it up like any other.
    if (HostContextLost(host))
    {
        return;
    }
    std::optional<PresetPrepareRequest> prepared = host.presetPrepare->TakeCompleted();
    if (!prepared && !host.pendingSwitch)
    {
        return;
    }

    // The GL work must hit this host's context. Engine callbacks fired from the
    // load (switch failed) carry the host as their user_data.
    BindHost(host);

    auto& pm = host.appData.projectm_engine;
    if (prepared && pm == nullptr)
    {
        prepared.reset(); // frees the job: no engine to load it into
        host.appData.loading = EM_FALSE;
    }
    else if (prepared)
    {
        host.presetSwitchFailed = false;
        // Instantiates and initializes the preset (GL objects, shader compile)
        // and starts the switch; on failure the engine raises
        // on_preset_switch_failed(), which clears `loading` and tells the page.
        // A switch still pending from an older load is superseded, in the engine
        // and here.
        // The preset draws its random values here. A seed for it is pinned now, not when the
        // load was asked for: the preset on screen draws from the same stream every frame.
        if (prepared->seed)
        {
            projectm_set_seed(pm, *prepared->seed);
        }
        projectm_load_prepared_preset(pm, prepared->job.release(), !prepared->hardCut);
        if (prepared->seed)
        {
            RestoreHostSeed(host);
        }
        host.pendingSwitch = PendingPresetSwitch{prepared->hardCut, prepared->playlistIndex};
    }
    PollPendingSwitch(host);
}
