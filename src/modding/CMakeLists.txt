add_library(reskate_modding STATIC
    src/deploy.cpp
    src/modding.cpp
    src/project.cpp
)
add_library(reskate::modding ALIAS reskate_modding)

target_include_directories(reskate_modding PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(reskate_modding PUBLIC reskate::sdk PRIVATE bcrypt)
target_compile_features(reskate_modding PUBLIC cxx_std_20)
