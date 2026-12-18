find_package(Eigen3 CONFIG REQUIRED)

add_library(blur_object OBJECT
    intern/cache.cpp
    intern/motion.cpp
    intern/object.cpp
    intern/renderer.cpp
    intern/storage.cpp
    intern/sync.cpp
)

target_sources(blur_object
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            object.cppm
    PRIVATE
        FILE_SET intern_modules
        TYPE CXX_MODULES
        FILES
            intern/cache.cppm
            intern/frame.cppm
            intern/motion.cppm
            intern/props.cppm
            intern/renderer.cppm
            intern/storage.cppm
            intern/sync.cppm
)

blur_target_shaders(blur_object
    VERTEX
        intern/shaders/fullscreen.hlsl
    PIXEL
        intern/shaders/blur.hlsl
)

target_link_libraries(blur_object
    PUBLIC
        extern_aviutl2_sdk
    PRIVATE
        blur_options
        Eigen3::Eigen
        blur_intern_aviutl
        blur_intern_container
        blur_intern_error
        blur_intern_math
        blur_intern_string
)
