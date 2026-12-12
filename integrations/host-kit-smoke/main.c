/*
 * host-kit-smoke: the installed host kit, from C99, without a GL context.
 *
 * Audio at 48 kHz in, the engine's 44.1 kHz out; one RGBA image converted to NV12; a transport
 * published and torn down. Exits non-zero on the first thing that is wrong.
 */
#include <projectM-4/host_kit.h>
#include <projectM-4/projectM.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                     \
    do                                                                       \
    {                                                                        \
        if (!(condition))                                                    \
        {                                                                    \
            fprintf(stderr, "host-kit-smoke: failed: %s (line %d)\n", #condition, __LINE__); \
            return 1;                                                        \
        }                                                                    \
    } while (0)

int main(void)
{
    enum
    {
        InputFrames = 4800
    };
    static float input[InputFrames * 2];
    static float output[8192 * 2];
    static const unsigned char white[4 * 4] = {255, 255, 255, 255, 255, 255, 255, 255,
                                               255, 255, 255, 255, 255, 255, 255, 255};
    unsigned char nv12[6];
    projectm_host_audio* audio;
    projectm_host_transport* transport;
    projectm_host_output* frames;
    projectm_host_frame frame;
    int major = 0;
    int minor = 0;
    int patch = 0;
    uint32_t got;
    int i;

    projectm_get_version_components(&major, &minor, &patch);
    printf("projectM %d.%d.%d\n", major, minor, patch);
    CHECK(major == 4);

    audio = projectm_host_audio_create(48000, 2, 0);
    CHECK(audio != NULL);
    for (i = 0; i < InputFrames; i++)
    {
        input[i * 2] = (float) (0.5 * sin(2.0 * 3.14159265358979 * 440.0 * i / 48000.0));
        input[i * 2 + 1] = input[i * 2];
    }
    CHECK(projectm_host_audio_push_interleaved(audio, input, PROJECTM_HOST_SAMPLE_FLOAT32, InputFrames) == InputFrames);
    got = projectm_host_audio_read(audio, output, 8192);
    /* 0.1 s at 44.1 kHz, less the half kernel still waiting for input. */
    CHECK(got > 4300 && got <= 4410);
    CHECK(projectm_host_audio_overflows(audio) == 0);
    projectm_host_audio_destroy(audio);

    CHECK(projectm_host_converted_size(PROJECTM_HOST_PIXEL_NV12, 2, 2) == sizeof(nv12));
    CHECK(projectm_host_convert_rgba(white, 2, 2, PROJECTM_HOST_PIXEL_NV12, nv12, sizeof(nv12)));
    CHECK(nv12[0] == 235 && nv12[4] == 128 && nv12[5] == 128);

    frames = projectm_host_output_create(PROJECTM_HOST_PIXEL_BGRA8);
    CHECK(frames != NULL);
    frame.struct_size = sizeof(frame);
    CHECK(!projectm_host_output_take(frames, &frame));
    projectm_host_output_destroy(frames);

    transport = projectm_host_transport_create();
    CHECK(transport != NULL);
    projectm_host_transport_publish(transport, 120.0, 0.0, 0.0, 4, true, projectm_host_clock_seconds());
    CHECK(!projectm_host_transport_apply(transport, NULL, 0.0));
    projectm_host_transport_destroy(transport);

    printf("host-kit-smoke: OK\n");
    return 0;
}
