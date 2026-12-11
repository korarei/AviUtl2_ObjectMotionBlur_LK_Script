add_library(blur_intern_aviutl OBJECT
    intern/aviutl.cpp
)

target_sources(blur_intern_aviutl
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            aviutl.cppm
)

target_link_libraries(blur_intern_aviutl
    PUBLIC
        extern_aviutl2_sdk
        blur_intern_string
    PRIVATE
        blur_options
)
