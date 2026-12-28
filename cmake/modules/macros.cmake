include_guard(GLOBAL)

find_program(FXC_EXECUTABLE fxc REQUIRED)
mark_as_advanced(FXC_EXECUTABLE)

function(blur_target_shaders target_name)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "target '${target_name}' does not exist")
    endif()

    set(stages VERTEX PIXEL COMPUTE)
    set(profiles vs_5_0 ps_5_0 cs_5_0)

    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "${stages}")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "unknown arguments passed to blur_target_shaders: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(arg_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "missing shader files for keywords: ${arg_KEYWORDS_MISSING_VALUES}")
    endif()

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    cmake_path(SET fxc_script NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../scripts/run_fxc.cmake")
    file(MAKE_DIRECTORY "${output_dir}")

    set(shader_headers "")
    foreach(stage profile IN ZIP_LISTS stages profiles)
        foreach(shader IN LISTS arg_${stage})
            cmake_path(ABSOLUTE_PATH shader BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
            cmake_path(GET shader STEM LAST_ONLY shader_name)
            set(shader_header "${output_dir}/${shader_name}.h")

            add_custom_command(
                OUTPUT "${shader_header}"
                COMMAND "${CMAKE_COMMAND}"
                    "-Dfxc=${FXC_EXECUTABLE}"
                    "-Dprofile=${profile}"
                    "-Dshader=${shader}"
                    "-Dshader_header=${shader_header}"
                    "-Dshader_name=${shader_name}"
                    -P "${fxc_script}"
                DEPENDS "${shader}" "${fxc_script}"
                DEPFILE "${shader_header}.d"
                CODEGEN
                VERBATIM
            )

            list(APPEND shader_headers "${shader_header}")
        endforeach()
    endforeach()

    if(shader_headers)
        target_sources(${target_name} PRIVATE ${shader_headers})
        target_include_directories(${target_name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
endfunction()
