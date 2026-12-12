/**
 * @file CApiRhythm.cpp
 * @brief The C API of projectM-4/rhythm.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/rhythm.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

using namespace libprojectM::CApi;

void projectm_get_rhythm_info(projectm_handle instance, projectm_rhythm_info* out_info)
{
    CApiGuard(__func__, [&] {
        if (out_info == nullptr)
        {
            return;
        }
        auto* projectMInstance = &Instance(instance);
        const auto& rhythm = projectMInstance->RhythmInfo();
        out_info->bpm = rhythm.bpm;
        out_info->beat_phase = rhythm.beatPhase;
        out_info->bar_phase = rhythm.barPhase;
        out_info->confidence = rhythm.confidence;
        out_info->beat_index = rhythm.beatIndex;
        out_info->section = rhythm.section;
        out_info->section_changed = rhythm.sectionChanged ? 1 : 0;
        out_info->beat = rhythm.beat ? 1 : 0;
        out_info->bar = rhythm.bar ? 1 : 0;
        out_info->beat_pulse = rhythm.beatPulse;
        out_info->onset = rhythm.onset;
    });
}
size_t projectm_get_rhythm_info_v2(projectm_handle instance, projectm_rhythm_info_v2* out_info, size_t size)
{
    return CApiGuard(__func__, static_cast<size_t>(0), [&]() -> size_t {
        if (out_info == nullptr || size < sizeof(out_info->struct_size))
        {
            return 0;
        }
        const auto& projectMInstance = Instance(instance);
        const auto& rhythm = projectMInstance.RhythmInfo();
        const auto& loudness = projectMInstance.FrameBandLoudness();

        projectm_rhythm_info_v2 info{};
        info.bpm = rhythm.bpm;
        info.beat_phase = rhythm.beatPhase;
        info.bar_phase = rhythm.barPhase;
        info.confidence = rhythm.confidence;
        info.beat_index = rhythm.beatIndex;
        info.section = rhythm.section;
        info.section_changed = rhythm.sectionChanged ? 1 : 0;
        info.beat = rhythm.beat ? 1 : 0;
        info.bar = rhythm.bar ? 1 : 0;
        info.beat_pulse = rhythm.beatPulse;
        info.onset = rhythm.onset;
        info.onset_low = rhythm.onsetLow;
        info.onset_mid = rhythm.onsetMid;
        info.onset_high = rhythm.onsetHigh;
        info.centroid = rhythm.centroid;
        info.flatness = rhythm.flatness;
        info.rms = rhythm.rms;
        info.bass = loudness.bass;
        info.bass_att = loudness.bassAtt;
        info.mid = loudness.mid;
        info.mid_att = loudness.midAtt;
        info.treb = loudness.treb;
        info.treb_att = loudness.trebAtt;

        // A caller built against an older header passes a shorter struct, a newer one a longer
        // struct: copy what both sides know about and say how much that was.
        const size_t written = std::min(size, sizeof(info));
        info.struct_size = static_cast<uint32_t>(written);
        std::memcpy(out_info, &info, written);
        return written;
    });
}
void projectm_set_rhythm_hint(projectm_handle instance, float bpm)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetRhythmHint(bpm);
    });
}
float projectm_get_rhythm_hint(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0f, [&]() -> float {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->RhythmHint();
    });
}
bool projectm_set_rhythm_transport(projectm_handle instance, const projectm_rhythm_transport* transport)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        if (transport == nullptr)
        {
            projectMInstance->ClearRhythmTransport();
            return true;
        }
        if (transport->struct_size < offsetof(projectm_rhythm_transport, playing) + sizeof(transport->playing))
        {
            return false;
        }
        libprojectM::Audio::RhythmAnalyzer::Transport value;
        value.bpm = transport->bpm;
        value.beatPosition = transport->beat_position;
        value.barStart = transport->bar_start;
        value.beatsPerBar = transport->beats_per_bar == 0 ? libprojectM::Audio::RhythmAnalyzer::BeatsPerBar
                                                          : static_cast<int>(std::min<uint32_t>(transport->beats_per_bar, 1024U));
        value.playing = transport->playing != 0;
        projectMInstance->SetRhythmTransport(value);
        return true;
    });
}
bool projectm_has_rhythm_transport(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->HasRhythmTransport();
    });
}
void projectm_set_preset_switch_policy(projectm_handle instance, projectm_preset_switch_policy policy, uint32_t bars)
{
    CApiGuard(__func__, [&] {
        using Policy = libprojectM::ProjectM::PresetSwitchPolicy;
        auto* projectMInstance = &Instance(instance);
        Policy value{Policy::Timer};
        switch (policy)
        {
            case PROJECTM_PRESET_SWITCH_BARS:
                value = Policy::Bars;
                break;
            case PROJECTM_PRESET_SWITCH_SECTION:
                value = Policy::Section;
                break;
            case PROJECTM_PRESET_SWITCH_TIMER:
            default:
                break;
        }
        projectMInstance->SetPresetSwitchPolicy(value, bars);
    });
}
projectm_preset_switch_policy projectm_get_preset_switch_policy(projectm_handle instance, uint32_t* out_bars)
{
    return CApiGuard(__func__, PROJECTM_PRESET_SWITCH_TIMER, [&]() -> projectm_preset_switch_policy {
        auto* projectMInstance = &Instance(instance);
        if (out_bars != nullptr)
        {
            *out_bars = projectMInstance->PresetSwitchBars();
        }
        return static_cast<projectm_preset_switch_policy>(projectMInstance->GetPresetSwitchPolicy());
    });
}
void projectm_set_soft_cut_duration_beats(projectm_handle instance, double beats)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetSoftCutDurationBeats(beats);
    });
}
double projectm_get_soft_cut_duration_beats(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->SoftCutDurationBeats();
    });
}
void projectm_set_hard_cut_on_beat(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);
        projectMInstance->SetHardCutOnBeat(enabled);
    });
}
bool projectm_get_hard_cut_on_beat(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* projectMInstance = &Instance(instance);
        return projectMInstance->HardCutOnBeat();
    });
}
void projectm_set_rhythm_latency(projectm_handle instance, double milliseconds)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetRhythmLatency(std::isfinite(milliseconds) ? milliseconds / 1000.0 : 0.0);
    });
}
double projectm_get_rhythm_latency(projectm_handle instance)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        return Instance(instance).RhythmLatency() * 1000.0;
    });
}
void projectm_set_preset_switch_phrase(projectm_handle instance, uint32_t bars)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetPresetSwitchPhrase(bars);
    });
}
uint32_t projectm_get_preset_switch_phrase(projectm_handle instance)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return Instance(instance).PresetSwitchPhrase();
    });
}
void projectm_set_section_hard_cut(projectm_handle instance, bool enabled)
{
    CApiGuard(__func__, [&] {
        Instance(instance).SetSectionHardCut(enabled);
    });
}
bool projectm_get_section_hard_cut(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).SectionHardCut();
    });
}
bool projectm_preset_is_held_for_downbeat(projectm_handle instance)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).PresetHeldForDownbeat();
    });
}
// The C and C++ enums are two spellings of one list.
static_assert(static_cast<int>(libprojectM::ProjectM::PresetSwitchPolicy::Bars) == PROJECTM_PRESET_SWITCH_BARS,
              "projectm_preset_switch_policy and ProjectM::PresetSwitchPolicy are out of sync");
static_assert(static_cast<int>(libprojectM::ProjectM::PresetSwitchPolicy::Section) == PROJECTM_PRESET_SWITCH_SECTION,
              "projectm_preset_switch_policy and ProjectM::PresetSwitchPolicy are out of sync");
