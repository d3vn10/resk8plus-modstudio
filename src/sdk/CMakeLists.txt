add_library(reskate_sdk STATIC
    src/asset_cache.cpp
    src/dbobject.cpp
    src/ebx.cpp
    src/extract.cpp
    src/initfs.cpp
    src/layout.cpp
    src/mesh.cpp
    src/sdk.cpp
    src/texture.cpp
    src/toc.cpp
)
target_include_directories(reskate_sdk SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/bcdec)
add_library(reskate::sdk ALIAS reskate_sdk)

target_include_directories(reskate_sdk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(reskate_sdk PUBLIC reskate::core PRIVATE bcrypt)
if(RESKATE_ENABLE_CAS_CODECS)
    target_link_libraries(reskate_sdk PRIVATE reskate_cas_codecs)
endif()
target_compile_features(reskate_sdk PUBLIC cxx_std_20)
