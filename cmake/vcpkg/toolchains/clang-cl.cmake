block(SCOPE_FOR VARIABLES)
    set(llvm_paths "")
    if(DEFINED ENV{VCINSTALLDIR})
        cmake_path(SET vc_llvm "$ENV{VCINSTALLDIR}")
        cmake_path(APPEND vc_llvm "Tools" "Llvm" "x64" "bin")
        list(APPEND llvm_paths "${vc_llvm}")
    endif()

    find_program(CLANG_CL_EXECUTABLE clang-cl PATHS ${llvm_paths} REQUIRED)
    find_program(LLD_LINK_EXECUTABLE lld-link PATHS ${llvm_paths} REQUIRED)
    mark_as_advanced(CLANG_CL_EXECUTABLE LLD_LINK_EXECUTABLE)
endblock()

set(CMAKE_C_COMPILER "${CLANG_CL_EXECUTABLE}")
set(CMAKE_CXX_COMPILER "${CLANG_CL_EXECUTABLE}")
set(CMAKE_LINKER_TYPE LLD)
set(CMAKE_C_USING_LINKER_LLD "${LLD_LINK_EXECUTABLE}")
set(CMAKE_CXX_USING_LINKER_LLD "${LLD_LINK_EXECUTABLE}")

if(DEFINED VCPKG_CRT_LINKAGE)
    set(CMAKE_MSVC_RUNTIME_LIBRARY
        "MultiThreaded$<$<CONFIG:Debug>:Debug>$<$<STREQUAL:${VCPKG_CRT_LINKAGE},dynamic>:DLL>"
    )
endif()
