add_library(extern_aviutl2_sdk INTERFACE)

target_include_directories(extern_aviutl2_sdk SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/aviutl2_sdk/include/aviutl2_sdk"
)

add_library(extern_nvof OBJECT
    nvidia_sdk/optical_flow/NvOF.cpp
    nvidia_sdk/optical_flow/NvOFD3D11.cpp
    nvidia_sdk/optical_flow/NvOFD3DCommon.cpp
)

target_include_directories(extern_nvof SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/nvidia_sdk/optical_flow"
)

target_compile_options(extern_nvof PRIVATE
    /utf-8
    /arch:AVX2
    /EHsc
    $<$<CONFIG:Release>:/Gy>
)

target_compile_definitions(extern_nvof PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
)
