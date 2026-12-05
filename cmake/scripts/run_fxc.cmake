cmake_minimum_required(VERSION 3.31)

function(_escape_path in_path out_var)
    cmake_path(SET path "${in_path}")
    cmake_path(ABSOLUTE_PATH path BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE)

    string(REPLACE "$" "$$" path "${path}")
    string(REPLACE "#" "\\#" path "${path}")
    string(REPLACE " " "\\ " path "${path}")

    set(${out_var} "${path}")
    return(PROPAGATE ${out_var})
endfunction()

execute_process(
    COMMAND "${fxc}"
        /nologo
        /T "${profile}"
        /O3
        /WX
        /Qstrip_reflect
        /Vi
        /Fh "${shader_header}"
        /Vn "g_${shader_name}"
        "${shader}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE fxc_output
    ERROR_VARIABLE fxc_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ENCODING AUTO
)

if(NOT result STREQUAL "0")
    message(FATAL_ERROR "fxc failed for '${shader}', result ${result}\n${fxc_output}")
endif()

if(NOT fxc_output STREQUAL "")
    message("${fxc_output}")
endif()

_escape_path("${shader_header}" dep_output)
_escape_path("${shader}" dep_input)
set(depfile "${dep_output}: ${dep_input}")

string(REGEX MATCHALL "(^|\n)[ \t]*Resolved to \\[[^\r\n]*\\]" includes "${fxc_output}")
foreach(include_line IN LISTS includes)
    string(REGEX REPLACE "^[\r\n \t]*Resolved to \\[(.*)\\]$" "\\1" include_file "${include_line}")
    _escape_path("${include_file}" include_file)
    string(APPEND depfile " ${include_file}")
endforeach()

file(WRITE "${shader_header}.d" "${depfile}\n")
