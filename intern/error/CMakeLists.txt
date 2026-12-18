add_library(blur_intern_error OBJECT
    intern/error.cpp
)

target_sources(blur_intern_error
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            error.cppm
)

target_link_libraries(blur_intern_error
    PRIVATE
        blur_options
)
