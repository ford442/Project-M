# projectm-render --mp4: every frame reaches ffmpeg, a missing or failing ffmpeg is a failed
# run that leaves no file behind, and, where ffmpeg and ffprobe are installed, the real file has
# every frame and the sound. Called by ctest with -DRENDER, -DPRESET, -DAUDIO and -DWORK_DIR.

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

# Renders 15 frames of 160x90 into WORK_DIR/<name> with the ffmpeg given.
function(render name ffmpeg result_var errors_var)
    execute_process(
            COMMAND ${CMAKE_COMMAND} -E env "FFMPEG=${ffmpeg}" "${RENDER}" --preset "${PRESET}" --audio "${AUDIO}"
            --width 160 --height 90 --fps 30 --duration 0.5 --mp4 "${WORK_DIR}/${name}"
            RESULT_VARIABLE result
            ERROR_VARIABLE errors
            )
    set(${result_var} "${result}" PARENT_SCOPE)
    set(${errors_var} "${errors}" PARENT_SCOPE)
endfunction()

function(stand_in name script)
    file(WRITE "${WORK_DIR}/${name}" "#!/bin/sh\n${script}\n")
    file(CHMOD "${WORK_DIR}/${name}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endfunction()

render(missing.mp4 "${WORK_DIR}/no-such-program" result errors)
if(result EQUAL 0 OR NOT errors MATCHES "--mp4 needs ffmpeg" OR EXISTS "${WORK_DIR}/missing.mp4")
    message(FATAL_ERROR "without ffmpeg (${result}): ${errors}")
endif()

# 15 frames * 160 * 90 * 4 bytes.
stand_in(counts "wc -c > '${WORK_DIR}/bytes'")
render(counted.mp4 "${WORK_DIR}/counts" result errors)
file(READ "${WORK_DIR}/bytes" bytes)
string(STRIP "${bytes}" bytes)
if(NOT result EQUAL 0 OR NOT bytes EQUAL 864000)
    message(FATAL_ERROR "ffmpeg got ${bytes} bytes, 864000 wanted (${result}): ${errors}")
endif()

# One that gives up is an error, and what was in the file before stays.
stand_in(gives_up "exit 3")
file(WRITE "${WORK_DIR}/kept.mp4" "somebody's")
render(kept.mp4 "${WORK_DIR}/gives_up" result errors)
file(READ "${WORK_DIR}/kept.mp4" kept)
if(result EQUAL 0 OR NOT kept STREQUAL "somebody's")
    message(FATAL_ERROR "a failing ffmpeg gave ${result} and left '${kept}': ${errors}")
endif()

execute_process(
        COMMAND "${RENDER}" --preset "${PRESET}" --width 161 --height 90 --mp4 "${WORK_DIR}/odd.mp4"
        RESULT_VARIABLE result
        ERROR_VARIABLE errors
        )
if(result EQUAL 0 OR NOT errors MATCHES "even width and height")
    message(FATAL_ERROR "an odd width was not refused (${result}): ${errors}")
endif()

find_program(FFMPEG ffmpeg)
find_program(FFPROBE ffprobe)
if(NOT FFMPEG OR NOT FFPROBE)
    message(STATUS "ffmpeg and ffprobe are not installed: the real file is not checked")
    return()
endif()
execute_process(COMMAND "${FFMPEG}" -hide_banner -encoders OUTPUT_VARIABLE encoders ERROR_QUIET)
if(NOT encoders MATCHES "libx264")
    message(STATUS "this ffmpeg has no libx264: the real file is not checked")
    return()
endif()
# A name that ffmpeg would take for an option and a protocol.
render("-a:b.mp4" "${FFMPEG}" result errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "--mp4 failed (${result}): ${errors}")
endif()
execute_process(
        COMMAND "${FFPROBE}" -v error -count_frames
        -show_entries stream=codec_name,width,height,r_frame_rate,nb_read_frames,color_space,duration
        -of default=noprint_wrappers=1 "file:${WORK_DIR}/-a:b.mp4"
        OUTPUT_VARIABLE info
        RESULT_VARIABLE result
        )
foreach(wanted codec_name=h264 width=160 height=90 r_frame_rate=30/1 nb_read_frames=15 color_space=bt709 codec_name=aac duration=0.5000)
    string(FIND "${info}" "${wanted}" found)
    if(NOT result EQUAL 0 OR found EQUAL -1)
        message(FATAL_ERROR "the file has no ${wanted}:\n${info}")
    endif()
endforeach()
message(STATUS "${info}")
