add_library(blur_intern_mapping OBJECT
    intern/mapping.cpp
)

target_sources(blur_intern_mapping
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            mapping.cppm
)

target_link_libraries(blur_intern_mapping
    PRIVATE
        blur_options
        ole32
)
