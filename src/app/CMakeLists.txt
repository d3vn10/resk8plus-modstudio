add_executable(reskate_studio_app WIN32 src/main.cpp)
set_target_properties(reskate_studio_app PROPERTIES OUTPUT_NAME "ReSkateStudio")
target_link_libraries(reskate_studio_app PRIVATE reskate::studio reskate::sdk shell32)
