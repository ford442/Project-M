#include "PlaylistCWrapper.hpp"

#include "projectM-4/callbacks.h"
#include "projectM-4/core.h"
#include "projectM-4/rhythm.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace libprojectM {
namespace Playlist {

namespace {

/**
 * The PlaylistCWrapper instances alive in this process. projectm_playlist_* checks a handle
 * against it before using it, so a stale or foreign handle is an error return, not a wild cast.
 */
struct LiveHandles {
    std::mutex mutex;
    std::unordered_set<const PlaylistCWrapper*> instances;
};

auto Handles() -> LiveHandles&
{
    static LiveHandles handles; // Process-wide on purpose: handles are process-wide pointers.
    return handles;
}

} // namespace

PlaylistCWrapper::PlaylistCWrapper(projectm_handle projectMInstance)
    : m_projectMInstance(projectMInstance)
{
    {
        auto& handles = Handles();
        std::lock_guard<std::mutex> lock(handles.mutex);
        handles.instances.insert(this);
    }

    if (m_projectMInstance != nullptr)
    {
        projectm_set_preset_switch_requested_event_callback(m_projectMInstance, &OnPresetSwitchRequested, this);
        projectm_set_preset_switch_failed_event_callback(m_projectMInstance, &OnPresetSwitchFailed, this);
        if (m_switchPolicySet)
        {
            projectm_set_preset_switch_policy(m_projectMInstance, m_switchPolicy, m_switchBars);
        }
    }
}


PlaylistCWrapper::~PlaylistCWrapper()
{
    auto& handles = Handles();
    std::lock_guard<std::mutex> lock(handles.mutex);
    handles.instances.erase(this);
}


auto PlaylistCWrapper::IsLive(const PlaylistCWrapper* instance) -> bool
{
    auto& handles = Handles();
    std::lock_guard<std::mutex> lock(handles.mutex);
    return handles.instances.count(instance) != 0;
}


void PlaylistCWrapper::SetSwitchPolicy(projectm_preset_switch_policy policy, uint32_t bars)
{
    m_switchPolicySet = true;
    m_switchPolicy = policy;
    m_switchBars = bars;
    if (m_projectMInstance != nullptr)
    {
        projectm_set_preset_switch_policy(m_projectMInstance, policy, bars);
    }
}


void PlaylistCWrapper::Connect(projectm_handle projectMInstance)
{
    if (m_projectMInstance != nullptr)
    {
        projectm_set_preset_switch_requested_event_callback(m_projectMInstance, nullptr, nullptr);
        projectm_set_preset_switch_failed_event_callback(m_projectMInstance, nullptr, nullptr);
    }

    m_projectMInstance = projectMInstance;

    if (m_projectMInstance != nullptr)
    {
        projectm_set_preset_switch_requested_event_callback(m_projectMInstance, &OnPresetSwitchRequested, this);
        projectm_set_preset_switch_failed_event_callback(m_projectMInstance, &OnPresetSwitchFailed, this);
    }
}


void PlaylistCWrapper::OnPresetSwitchRequested(bool isHardCut, void* userData)
{
    if (userData == nullptr)
    {
        return;
    }

    auto* playlist = reinterpret_cast<PlaylistCWrapper*>(userData);

    try
    {
        playlist->PlayPresetIndex(playlist->NextPresetIndex(), isHardCut);
    }
    catch (PlaylistEmptyException&)
    {
    }
}


void PlaylistCWrapper::OnPresetSwitchFailed(const char* presetFilename, const char* message, void* userData)
{
    if (userData == nullptr)
    {
        return;
    }

    auto* playlist = reinterpret_cast<PlaylistCWrapper*>(userData);

    playlist->m_lastPresetSwitchFailed = true;
    playlist->m_lastFailedPresetFileName = presetFilename;
    playlist->m_lastFailedPresetError = message;

    auto lastDirection = playlist->GetLastNavigationDirection();

    if (lastDirection != NavigationDirection::Last)
    {
        // Don't let the user go back to a broken preset.
        playlist->RemoveLastHistoryEntry();
    }
}


void PlaylistCWrapper::SetRetryCount(uint32_t retryCount)
{
    m_presetSwitchRetryCount = retryCount;
}


auto PlaylistCWrapper::RetryCount() -> uint32_t
{
    return m_presetSwitchRetryCount;
}


void PlaylistCWrapper::SetPresetSwitchedCallback(projectm_playlist_preset_switched_event callback, void* userData)
{
    m_presetSwitchedEventCallback = callback;
    m_presetSwitchedEventUserData = userData;
}


void PlaylistCWrapper::SetPresetSwitchFailedCallback(projectm_playlist_preset_switch_failed_event callback, void* userData)
{
    m_presetSwitchFailedEventCallback = callback;
    m_presetSwitchFailedEventUserData = userData;
}


void PlaylistCWrapper::SetPresetLoadCallback(projectm_playlist_preset_load_event callback, void* userData)
{
    m_presetLoadEventCallback = callback;
    m_presetLoadEventUserData = userData;
}


void PlaylistCWrapper::PlayPresetIndex(uint32_t index, bool hardCut)
{
    m_hardCutRequested = hardCut;

    auto& playlistItems = Items();

    uint32_t failedCount = 0;
    while (true)
    {
        if (playlistItems.size() <= index)
        {
            return;
        }

        const auto& filename = playlistItems.at(index).Filename();

        // If a preset load callback is set, give the application a chance to handle loading
        if (m_presetLoadEventCallback != nullptr)
        {
            if (m_presetLoadEventCallback(index, filename.c_str(), hardCut, m_presetLoadEventUserData))
            {
                // Application handled the load - return without further action.
                // The app is responsible for calling projectm_load_preset_file/data,
                // handling errors, and firing the switched event when ready.
                return;
            }
        }

        // Default behavior: load from filesystem
        projectm_load_preset_file(m_projectMInstance, filename.c_str(), !hardCut);

        if (!m_lastPresetSwitchFailed)
        {
            break;
        }

        failedCount++;

        if (failedCount >= m_presetSwitchRetryCount)
        {
            if (m_presetSwitchFailedEventCallback != nullptr)
            {
                m_presetSwitchFailedEventCallback(m_lastFailedPresetFileName.c_str(),
                                                  m_lastFailedPresetError.c_str(),
                                                  m_presetSwitchFailedEventUserData);
            }

            return;
        }

        m_lastPresetSwitchFailed = false;

        // Remove failed preset from playlist
        RemoveItem(index);

        if (playlistItems.empty())
        {
            return;
        }

        // Set next index to proper value depending on navigation
        switch (GetLastNavigationDirection())
        {
            case NavigationDirection::Last:
                index = LastPresetIndex();
                break;
            case NavigationDirection::Next:
                index = NextPresetIndex();
                break;
            case NavigationDirection::Previous:
                index = PreviousPresetIndex();
                break;
        }
    }

    if (m_presetSwitchedEventCallback != nullptr)
    {
        m_presetSwitchedEventCallback(hardCut, index, m_presetSwitchedEventUserData);
    }
}


void PlaylistCWrapper::SetLastNavigationDirection(NavigationDirection direction)
{
    m_lastNavigationDirection = direction;
}


auto PlaylistCWrapper::GetLastNavigationDirection() const -> NavigationDirection
{
    return m_lastNavigationDirection;
}

} // namespace Playlist
} // namespace libprojectM

namespace {

using libprojectM::Playlist::PlaylistCWrapper;
using libprojectM::Playlist::PlaylistEmptyException;

/**
 * @brief Runs one playlist C API export's body so that no exception crosses the C ABI.
 *
 * The same pattern as the core API's CApiGuard (ProjectMCWrapper.cpp): anything @a body throws,
 * including the std::invalid_argument for a null or unknown handle from Instance(), makes the
 * export return @a fallback. The playlist library has no logger, so nothing is logged.
 */
template<typename Body>
auto CApiGuard(std::invoke_result_t<Body&> fallback, Body&& body) noexcept -> std::invoke_result_t<Body&>
{
    try
    {
        return body();
    }
    catch (...)
    {
    }
    return fallback;
}

template<typename Body>
void CApiGuard(Body&& body) noexcept
{
    CApiGuard(false, [&body] {
        body();
        return true;
    });
}

auto Instance(projectm_playlist_handle instance) -> PlaylistCWrapper&
{
    auto* playlist = reinterpret_cast<PlaylistCWrapper*>(instance);
    if (playlist == nullptr || !PlaylistCWrapper::IsLive(playlist))
    {
        throw std::invalid_argument("unknown projectm_playlist_handle");
    }
    return *playlist;
}

/**
 * @brief Copies @a strings into a null-terminated array of new[]'d C strings.
 *
 * Nothing leaks if an allocation throws part way: the strings are owned until the array is
 * handed out.
 */
template<typename Iterator, typename GetString>
auto ToCStringArray(Iterator begin, Iterator end, GetString getString) -> char**
{
    std::vector<std::unique_ptr<char[]>> owned;
    for (auto it = begin; it != end; ++it)
    {
        const std::string value = getString(*it);
        auto copy = std::make_unique<char[]>(value.length() + 1);
        value.copy(copy.get(), value.length());
        owned.push_back(std::move(copy));
    }

    auto* array = new char* [owned.size() + 1] {};
    for (size_t index = 0; index < owned.size(); index++)
    {
        array[index] = owned[index].release();
    }
    return array;
}

auto ToCString(const std::string& value) -> char*
{
    auto* buffer = new char[value.length() + 1]{};
    value.copy(buffer, value.length());
    return buffer;
}

/**
 * @brief Plays the index @a select returns, the shared body of the navigation exports.
 * @return The new position, or 0 if the playlist is empty.
 */
template<typename Select>
auto Navigate(projectm_playlist_handle instance, PlaylistCWrapper::NavigationDirection direction,
              bool hardCut, Select select) -> uint32_t
{
    auto& playlist = Instance(instance);
    playlist.SetLastNavigationDirection(direction);
    try
    {
        auto newIndex = select(playlist);
        playlist.PlayPresetIndex(newIndex, hardCut);
        return playlist.PresetIndex();
    }
    catch (PlaylistEmptyException&)
    {
        return 0;
    }
}

} // namespace


void projectm_playlist_free_string(char* string)
{
    CApiGuard([&] {
        delete[] string;
    });
}


void projectm_playlist_free_string_array(char** array)
{
    CApiGuard([&] {
        if (array == nullptr)
        {
            return;
        }
        for (int index{0}; array[index] != nullptr; index++)
        {
            delete[] array[index];
        }
        delete[] array;
    });
}


auto projectm_playlist_create(projectm_handle projectm_instance) -> projectm_playlist_handle
{
    return CApiGuard(nullptr, [&]() -> projectm_playlist_handle {
        auto* instance = new PlaylistCWrapper(projectm_instance);
        return reinterpret_cast<projectm_playlist*>(instance);
    });
}


void projectm_playlist_destroy(projectm_playlist_handle instance)
{
    CApiGuard([&] {
        if (instance == nullptr)
        {
            return;
        }
        delete &Instance(instance);
    });
}


void projectm_playlist_set_preset_switched_event_callback(projectm_playlist_handle instance,
                                                          projectm_playlist_preset_switched_event callback,
                                                          void* user_data)
{
    CApiGuard([&] {
        Instance(instance).SetPresetSwitchedCallback(callback, user_data);
    });
}


void projectm_playlist_set_preset_switch_failed_event_callback(projectm_playlist_handle instance,
                                                               projectm_playlist_preset_switch_failed_event callback,
                                                               void* user_data)
{
    CApiGuard([&] {
        Instance(instance).SetPresetSwitchFailedCallback(callback, user_data);
    });
}


void projectm_playlist_set_preset_load_event_callback(projectm_playlist_handle instance,
                                                      projectm_playlist_preset_load_event callback,
                                                      void* user_data)
{
    CApiGuard([&] {
        Instance(instance).SetPresetLoadCallback(callback, user_data);
    });
}


void projectm_playlist_connect(projectm_playlist_handle instance, projectm_handle projectm_instance)
{
    CApiGuard([&] {
        Instance(instance).Connect(projectm_instance);
    });
}


auto projectm_playlist_size(projectm_playlist_handle instance) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Instance(instance).Size();
    });
}


void projectm_playlist_clear(projectm_playlist_handle instance)
{
    CApiGuard([&] {
        Instance(instance).Clear();
    });
}


auto projectm_playlist_items(projectm_playlist_handle instance, uint32_t start, uint32_t count) -> char**
{
    return CApiGuard(nullptr, [&]() -> char** {
        const auto& items = Instance(instance).Items();

        size_t first = std::min(static_cast<size_t>(start), items.size());
        size_t last = std::min(static_cast<size_t>(start) + count, items.size());

        return ToCStringArray(items.cbegin() + static_cast<std::ptrdiff_t>(first),
                              items.cbegin() + static_cast<std::ptrdiff_t>(last),
                              [](const libprojectM::Playlist::Item& item) {
                                  return item.Filename();
                              });
    });
}


char* projectm_playlist_item(projectm_playlist_handle instance, uint32_t index)
{
    return CApiGuard(nullptr, [&]() -> char* {
        auto& playlist = Instance(instance);

        if (playlist.Empty() || index >= playlist.Size())
        {
            return nullptr;
        }

        return ToCString(playlist.Items().at(index).Filename());
    });
}


auto projectm_playlist_add_path(projectm_playlist_handle instance, const char* path,
                                bool recurse_subdirs, bool allow_duplicates) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        if (path == nullptr)
        {
            return 0;
        }
        return Instance(instance).AddPath(path, libprojectM::Playlist::Playlist::InsertAtEnd, recurse_subdirs, allow_duplicates);
    });
}


auto projectm_playlist_insert_path(projectm_playlist_handle instance, const char* path,
                                   uint32_t index, bool recurse_subdirs, bool allow_duplicates) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        if (path == nullptr)
        {
            return 0;
        }
        return Instance(instance).AddPath(path, index, recurse_subdirs, allow_duplicates);
    });
}


auto projectm_playlist_add_preset(projectm_playlist_handle instance, const char* filename,
                                  bool allow_duplicates) -> bool
{
    return CApiGuard(false, [&]() -> bool {
        if (filename == nullptr)
        {
            return false;
        }
        return Instance(instance).AddItem(filename, libprojectM::Playlist::Playlist::InsertAtEnd, allow_duplicates);
    });
}


auto projectm_playlist_insert_preset(projectm_playlist_handle instance, const char* filename,
                                     uint32_t index, bool allow_duplicates) -> bool
{
    return CApiGuard(false, [&]() -> bool {
        if (filename == nullptr)
        {
            return false;
        }
        return Instance(instance).AddItem(filename, index, allow_duplicates);
    });
}


uint32_t projectm_playlist_add_presets(projectm_playlist_handle instance, const char** filenames,
                                       uint32_t count, bool allow_duplicates)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        if (filenames == nullptr)
        {
            return 0;
        }

        auto& playlist = Instance(instance);

        uint32_t addCount{0};

        for (uint32_t index{0}; index < count; ++index)
        {
            if (filenames[index] == nullptr)
            {
                continue;
            }

            if (playlist.AddItem(filenames[index], libprojectM::Playlist::Playlist::InsertAtEnd, allow_duplicates))
            {
                addCount++;
            }
        }

        return addCount;
    });
}


auto projectm_playlist_insert_presets(projectm_playlist_handle instance, const char** filenames,
                                      uint32_t count, unsigned int index, bool allow_duplicates) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        if (filenames == nullptr)
        {
            return 0;
        }

        auto& playlist = Instance(instance);

        uint32_t addCount{0};

        for (uint32_t filenameIndex{0}; filenameIndex < count; ++filenameIndex)
        {
            if (filenames[filenameIndex] == nullptr)
            {
                continue;
            }

            if (playlist.AddItem(filenames[filenameIndex], index + addCount, allow_duplicates))
            {
                addCount++;
            }
        }

        return addCount;
    });
}


bool projectm_playlist_remove_preset(projectm_playlist_handle instance, uint32_t index)
{
    return CApiGuard(false, [&]() -> bool {
        return Instance(instance).RemoveItem(index);
    });
}


uint32_t projectm_playlist_remove_presets(projectm_playlist_handle instance, uint32_t index,
                                          uint32_t count)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        auto& playlist = Instance(instance);

        uint32_t removeCount{0};

        for (uint32_t iteration{0}; iteration < count; ++iteration)
        {
            if (!playlist.RemoveItem(index))
            {
                // No need to iterate further, as the end of the playlist was reached.
                break;
            }

            removeCount++;
        }

        return removeCount;
    });
}


bool projectm_playlist_get_shuffle(projectm_playlist_handle instance)
{
    return CApiGuard(false, [&]() -> bool {
        return Instance(instance).Shuffle();
    });
}


void projectm_playlist_set_shuffle(projectm_playlist_handle instance, bool shuffle)
{
    CApiGuard([&] {
        Instance(instance).SetShuffle(shuffle);
    });
}


void projectm_playlist_sort(projectm_playlist_handle instance, uint32_t start_index, uint32_t count,
                            projectm_playlist_sort_predicate predicate, projectm_playlist_sort_order order)
{
    // A caller may pass any value across the C ABI (the API test passes 100 and 200 and expects the
    // defaults). Read the enums as ints here, before the lambda: capturing them by reference makes
    // the lambda load an out-of-range enum from memory, which UBSan (-fsanitize=enum, gcc) reports.
    const int predicateValue = static_cast<int>(predicate);
    const int orderValue = static_cast<int>(order);

    CApiGuard([&] {
        auto& playlist = Instance(instance);

        libprojectM::Playlist::Playlist::SortPredicate predicatePlaylist{libprojectM::Playlist::Playlist::SortPredicate::FullPath};
        libprojectM::Playlist::Playlist::SortOrder orderPlaylist{libprojectM::Playlist::Playlist::SortOrder::Ascending};

        if (predicateValue == SORT_PREDICATE_FILENAME_ONLY)
        {
            predicatePlaylist = libprojectM::Playlist::Playlist::SortPredicate::FilenameOnly;
        }

        if (orderValue == SORT_ORDER_DESCENDING)
        {
            orderPlaylist = libprojectM::Playlist::Playlist::SortOrder::Descending;
        }

        playlist.Sort(start_index, count, predicatePlaylist, orderPlaylist);
    });
}


uint32_t projectm_playlist_get_retry_count(projectm_playlist_handle instance)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Instance(instance).RetryCount();
    });
}


void projectm_playlist_set_switch_policy(projectm_playlist_handle instance, projectm_preset_switch_policy policy,
                                        uint32_t bars)
{
    CApiGuard([&] {
        Instance(instance).SetSwitchPolicy(policy, bars);
    });
}


void projectm_playlist_set_retry_count(projectm_playlist_handle instance, uint32_t retry_count)
{
    CApiGuard([&] {
        Instance(instance).SetRetryCount(retry_count);
    });
}


auto projectm_playlist_get_position(projectm_playlist_handle instance) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        auto& playlist = Instance(instance);
        try
        {
            return playlist.PresetIndex();
        }
        catch (PlaylistEmptyException&)
        {
            return 0;
        }
    });
}


auto projectm_playlist_set_position(projectm_playlist_handle instance, uint32_t new_position,
                                    bool hard_cut) -> uint32_t
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Navigate(instance, PlaylistCWrapper::NavigationDirection::Next, hard_cut,
                        [new_position](PlaylistCWrapper& playlist) { return playlist.SetPresetIndex(new_position); });
    });
}


uint32_t projectm_playlist_play_next(projectm_playlist_handle instance, bool hard_cut)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Navigate(instance, PlaylistCWrapper::NavigationDirection::Next, hard_cut,
                        [](PlaylistCWrapper& playlist) { return playlist.NextPresetIndex(); });
    });
}


uint32_t projectm_playlist_play_previous(projectm_playlist_handle instance, bool hard_cut)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Navigate(instance, PlaylistCWrapper::NavigationDirection::Previous, hard_cut,
                        [](PlaylistCWrapper& playlist) { return playlist.PreviousPresetIndex(); });
    });
}


uint32_t projectm_playlist_play_last(projectm_playlist_handle instance, bool hard_cut)
{
    return CApiGuard(0U, [&]() -> uint32_t {
        return Navigate(instance, PlaylistCWrapper::NavigationDirection::Last, hard_cut,
                        [](PlaylistCWrapper& playlist) { return playlist.LastPresetIndex(); });
    });
}


void projectm_playlist_set_filter(projectm_playlist_handle instance, const char** filter_list,
                                  size_t count)
{
    CApiGuard([&] {
        auto& playlist = Instance(instance);

        std::vector<std::string> filterList;
        for (size_t index = 0; filter_list != nullptr && index < count; index++)
        {
            if (filter_list[index] == nullptr)
            {
                continue;
            }
            filterList.emplace_back(filter_list[index]);
        }

        playlist.Filter().SetList(filterList);
    });
}


auto projectm_playlist_get_filter(projectm_playlist_handle instance, size_t* count) -> char**
{
    return CApiGuard(nullptr, [&]() -> char** {
        const auto& filterList = Instance(instance).Filter().List();

        auto* array = ToCStringArray(filterList.cbegin(), filterList.cend(),
                                     [](const std::string& filter) {
                                         return filter;
                                     });

        if (count != nullptr)
        {
            *count = filterList.size();
        }
        return array;
    });
}


auto projectm_playlist_apply_filter(projectm_playlist_handle instance) -> size_t
{
    return CApiGuard(static_cast<size_t>(0), [&]() -> size_t {
        return Instance(instance).ApplyFilter();
    });
}
