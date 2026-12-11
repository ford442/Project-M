/**
 * @file RhythmInfoCApi.c
 * @brief The rhythm getters called from C, compiled as C (RhythmInfoV2Test.cpp drives it).
 *
 * The header test only proves rhythm.h parses as C; this proves a C host can use both structs
 * the way the documentation says: v1 as is, v2 with struct_size set to sizeof.
 */

#include <projectM-4/rhythm.h>

#include <stddef.h>
#include <string.h>

/* The v2 struct must start with its size, or it cannot be versioned. */
typedef char StructSizeIsFirst[offsetof(projectm_rhythm_info_v2, struct_size) == 0 ? 1 : -1];

int ProjectMTestRhythmInfoFromC(projectm_handle instance, projectm_rhythm_info* outV1, projectm_rhythm_info_v2* outV2)
{
    size_t written;

    memset(outV1, 0, sizeof(*outV1));
    projectm_get_rhythm_info(instance, outV1);

    memset(outV2, 0, sizeof(*outV2));
    outV2->struct_size = (uint32_t) sizeof(*outV2);
    written = projectm_get_rhythm_info_v2(instance, outV2, sizeof(*outV2));
    if (written != sizeof(*outV2) || outV2->struct_size != sizeof(*outV2))
    {
        return 0;
    }
    return 1;
}
