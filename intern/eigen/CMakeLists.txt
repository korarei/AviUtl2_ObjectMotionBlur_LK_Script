find_package(Eigen3 CONFIG REQUIRED)

add_library(blur_intern_eigen OBJECT)

target_sources(blur_intern_eigen
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            eigen.cppm
)

target_link_libraries(blur_intern_eigen
    PRIVATE
        blur_options
        Eigen3::Eigen
)
