add_library(blur_scene OBJECT
    intern/render.cpp
    intern/scene.cpp
)

blur_target_shaders(blur_scene
    VERTEX
        intern/shaders/fullscreen.hlsl
    PIXEL
        intern/shaders/convert.hlsl
        intern/shaders/decode.hlsl
        intern/shaders/premultiply.hlsl
        intern/shaders/push.hlsl
        intern/shaders/pull.hlsl
        intern/shaders/resolve.hlsl
        intern/shaders/propagate.hlsl
        intern/shaders/blur.hlsl
        intern/shaders/debug.hlsl
    COMPUTE
        intern/shaders/smooth.hlsl
)

target_link_libraries(blur_scene PRIVATE
    blur_options
    blur_intern_aviutl
    blur_intern_error
    extern_nvof
)
