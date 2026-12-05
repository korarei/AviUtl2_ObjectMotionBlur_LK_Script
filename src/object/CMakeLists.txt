find_package(Eigen3 CONFIG REQUIRED)

add_library(blur_object OBJECT
    intern/object.cpp
    intern/render.cpp
)

blur_target_shaders(blur_object
    VERTEX
        intern/shaders/fullscreen.hlsl
    PIXEL
        intern/shaders/blur.hlsl
)

target_compile_definitions(blur_object PRIVATE
    EIGEN_MPL2_ONLY
)

target_link_libraries(blur_object PRIVATE
    blur_options
    Eigen3::Eigen
    blur_intern_aviutl
    blur_intern_error
)
