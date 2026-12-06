add_library(reskate_studio STATIC src/asset_browser.cpp src/workspace.cpp)
add_library(reskate::studio ALIAS reskate_studio)
target_include_directories(reskate_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(reskate_studio PUBLIC reskate::modding PRIVATE user32 comctl32 ole32)
