add_library(blur_intern_string OBJECT
    intern/string.cpp
)

target_sources(blur_intern_string
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            string.cppm
)

target_link_libraries(blur_intern_string
    PRIVATE
        blur_options
        blur_intern_error
)
