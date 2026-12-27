add_library(blur_intern_math OBJECT)

target_sources(blur_intern_math
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            math.cppm
)

target_link_libraries(blur_intern_math
    PRIVATE
        blur_options
        blur_intern_eigen
)
