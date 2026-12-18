find_package(Eigen3 CONFIG REQUIRED)

add_library(blur_intern_math OBJECT)

target_sources(blur_intern_math
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            math.cppm
)

target_link_libraries(blur_intern_math
    PUBLIC
        Eigen3::Eigen
    PRIVATE
        blur_options
)
