add_library(blur_intern_container OBJECT)

target_sources(blur_intern_container
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            container.cppm
)

target_link_libraries(blur_intern_container
    PRIVATE
        blur_options
        blur_intern_error
)
