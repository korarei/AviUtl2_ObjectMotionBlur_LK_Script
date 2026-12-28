find_path(SFL_INCLUDE_DIR NAMES sfl/small_vector.hpp REQUIRED)

add_library(blur_intern_container OBJECT)

target_include_directories(blur_intern_container SYSTEM PRIVATE "${SFL_INCLUDE_DIR}")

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
