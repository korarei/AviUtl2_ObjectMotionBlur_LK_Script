add_library(blur_object OBJECT
    intern/cache.cpp
    intern/motion.cpp
    intern/object.cpp
    intern/props.cpp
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
            intern/curve.cppm
            intern/frame.cppm
            intern/motion.cppm
            intern/props.cppm
            intern/renderer.cppm
            intern/storage.cppm
            intern/sync.cppm
            intern/types.cppm
)

blur_target_shaders(blur_object
    VERTEX
        intern/shaders/fullscreen.hlsl
    PIXEL
        intern/shaders/blur.hlsl
)

target_link_libraries(blur_object
    PRIVATE
        extern_aviutl2_sdk
        blur_options
        blur_intern_aviutl
        blur_intern_container
        blur_intern_eigen
        blur_intern_error
        blur_intern_mapping
        blur_intern_math
        blur_intern_string
)
