add_library(blur_intern_aviutl OBJECT
    intern/aviutl.cpp
)

target_link_libraries(blur_intern_aviutl
    PUBLIC
        extern_aviutl2_sdk
    PRIVATE
        blur_options
)
