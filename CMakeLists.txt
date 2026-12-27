cmake_minimum_required(VERSION 4.5.0)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(PROJECT_VERSION "0.1.0" CACHE STRING "Project version")
set(AVIUTL2_VERSION "2000100" CACHE STRING "Minimum required AviUtl2 version")

if(PROJECT_VERSION STREQUAL "")
    message(FATAL_ERROR "expected a non-empty PROJECT_VERSION")
endif()

if(NOT AVIUTL2_VERSION MATCHES "^[0-9]+$")
    message(FATAL_ERROR "invalid AVIUTL2_VERSION '${AVIUTL2_VERSION}', expected one or more digits")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")

project(MotionBlur_K VERSION "${PROJECT_VERSION}" LANGUAGES CXX)

if(NOT "${CMAKE_TOOLCHAIN_FILE}" STREQUAL "")
endif()

if(NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "expected Windows x64, found '${CMAKE_SYSTEM_NAME}/${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}'")
endif()

if(NOT MSVC)
    message(FATAL_ERROR "expected MSVC-compatible frontend, found '${CMAKE_CXX_COMPILER_FRONTEND_VARIANT}'")
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS "19.50")
    message(FATAL_ERROR "expected MSVC 19.50 or newer, found ${CMAKE_CXX_COMPILER_VERSION}")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS "22")
    message(FATAL_ERROR "expected clang-cl 22 or newer, found ${CMAKE_CXX_COMPILER_VERSION}")
endif()

if(NOT CMAKE_CXX_COMPILER_LINKER_ID STREQUAL "MSVC" AND NOT CMAKE_CXX_COMPILER_LINKER_ID STREQUAL "LLD")
    message(FATAL_ERROR "expected link.exe or lld-link.exe, found linker ID '${CMAKE_CXX_COMPILER_LINKER_ID}'")
endif()

if((CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CMAKE_CXX_COMPILER_LINKER_ID STREQUAL "MSVC")
    OR (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_LINKER_ID STREQUAL "LLD"))
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    string(REPLACE " -TP " " " CMAKE_CXX_COMPILE_OBJECT "${CMAKE_CXX_COMPILE_OBJECT}")
endif()

include(cmake/modules/macros.cmake)

add_library(blur_options INTERFACE)

target_include_directories(blur_options INTERFACE
    "${PROJECT_SOURCE_DIR}"
)

target_compile_features(blur_options INTERFACE cxx_std_23)

target_compile_options(blur_options INTERFACE
    /utf-8
    /arch:AVX2
    /EHsc
    /W4
    /permissive-
    /sdl
    $<$<CONFIG:Release>:/Gy>
)

target_compile_definitions(blur_options INTERFACE
    NOMINMAX
    UNICODE
    _UNICODE
    STRICT
    STRICT_TYPED_ITEMIDS
    WIN32_LEAN_AND_MEAN
    PROJECT_VERSION=L"${PROJECT_VERSION}"
)

target_link_options(blur_options INTERFACE
    "$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF>"
)

add_subdirectory(extern)
add_subdirectory(intern)
add_subdirectory(src/object)
add_subdirectory(src/scene)

add_library(blur SHARED
    src/main.cpp
)

target_compile_definitions(blur PRIVATE
    AVIUTL2_VERSION=${AVIUTL2_VERSION}u
)

target_link_libraries(blur PRIVATE
    blur_options
    blur_intern_aviutl
    blur_intern_container
    blur_intern_eigen
    blur_intern_error
    blur_intern_mapping
    blur_intern_math
    blur_intern_string
    blur_object
    blur_scene
)

set_target_properties(blur PROPERTIES
    PREFIX ""
    OUTPUT_NAME "${PROJECT_NAME}"
    SUFFIX ".aux2"
)
