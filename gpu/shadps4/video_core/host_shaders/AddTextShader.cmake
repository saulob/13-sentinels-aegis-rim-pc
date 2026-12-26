# SPDX-License-Identifier: GPL-2.0-or-later
# Preprocesses a GLSL file into a string without directives: the renderer puts the #version of its context in front.

execute_process(COMMAND "${GLSLANG}" -E ${DEFINES} "${SOURCE}" OUTPUT_VARIABLE TEXT RESULT_VARIABLE RESULT)
if (NOT RESULT EQUAL 0)
    message(FATAL_ERROR "glslang could not preprocess ${SOURCE}: ${TEXT}")
endif()
string(REPLACE "\r" "" TEXT "${TEXT}")
string(REGEX REPLACE "(^|\n)#[^\n]*" "\\1" TEXT "${TEXT}")
string(REGEX REPLACE "\n[ \n]*\n" "\n" TEXT "${TEXT}")
file(WRITE "${HEADER_FILE}" "#pragma once\ninline constexpr const char* ${SYMBOL} = R\"glsl(${TEXT})glsl\";\n")
