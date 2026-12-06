add_library(reskate_core STATIC
    src/async.cpp
    src/cache.cpp
    src/cli.cpp
)
add_library(reskate::core ALIAS reskate_core)

target_include_directories(reskate_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(reskate_core PUBLIC cxx_std_20)
