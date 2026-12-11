#include <projectM-4/Logging.hpp>
#include <projectM-4/ProjectM.hpp>
#include <projectM-4/rhythm.h>

int main()
{
    auto logLevel = libprojectM::Logging::GetLogLevel();

    libprojectM::ProjectM pm;

    auto frameData = pm.PCM().GetFrameAudioData();

    // Both rhythm getters link from the installed library: the original struct and the
    // size-versioned one. A null handle is refused, so this needs no GL context.
    projectm_rhythm_info rhythm{};
    projectm_get_rhythm_info(nullptr, &rhythm);
    projectm_rhythm_info_v2 rhythmV2{};
    rhythmV2.struct_size = sizeof(rhythmV2);
    if (projectm_get_rhythm_info_v2(nullptr, &rhythmV2, sizeof(rhythmV2)) != 0)
    {
        return 1;
    }

    return 0;
}
