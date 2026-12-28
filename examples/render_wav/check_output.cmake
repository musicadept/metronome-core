# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
# Runs the example in an empty directory and checks click.wav: 44-byte header, 441000 frames, 16-bit mono 44.1 kHz.
file(REMOVE_RECURSE "${DIR}")
file(MAKE_DIRECTORY "${DIR}")
execute_process(COMMAND "${EXE}" WORKING_DIRECTORY "${DIR}" RESULT_VARIABLE status)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "render_wav exited with ${status}")
endif()
file(SIZE "${DIR}/click.wav" size)
math(EXPR frames "(${size} - 44) / 2")
if(NOT size EQUAL 882044)
  message(FATAL_ERROR "click.wav has ${size} bytes (${frames} frames), expected 882044 (441000 frames)")
endif()
file(READ "${DIR}/click.wav" header LIMIT 44 HEX)
# "RIFF", size, "WAVEfmt ", 16, PCM, 1 channel, 44100 Hz, 88200 bytes/s, 2 bytes/frame, 16 bits, "data", 882000
if(NOT header STREQUAL "5249464674750d0057415645666d7420100000000100010044ac000088580100020010006461746150750d00")
  message(FATAL_ERROR "unexpected WAV header: ${header}")
endif()
message(STATUS "click.wav: ${frames} frames")
