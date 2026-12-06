add_library(reskate_sdk STATIC
    src/ebx.cpp
    src/extract.cpp
    src/layout.cpp
    src/sdk.cpp
    src/toc.cpp
)
add_library(reskate::sdk ALIAS reskate_sdk)

target_include_directories(reskate_sdk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(reskate_sdk PUBLIC reskate::core)
target_compile_features(reskate_sdk PUBLIC cxx_std_20)
