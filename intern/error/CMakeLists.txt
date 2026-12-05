add_library(blur_intern_error OBJECT
    intern/error.cpp
)

target_link_libraries(blur_intern_error PRIVATE
    blur_options
)
