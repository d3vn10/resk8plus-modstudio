add_executable(reskate_studio_app WIN32 src/main.cpp)
set_target_properties(reskate_studio_app PROPERTIES OUTPUT_NAME "ReSkateStudio")
target_link_libraries(reskate_studio_app PRIVATE reskate::studio reskate::sdk reskate::modding shell32)

set(RESKATE_VGMSTREAM_DIR "" CACHE PATH "Directory containing the Windows vgmstream CLI distribution")
if(RESKATE_VGMSTREAM_DIR)
    if(NOT EXISTS "${RESKATE_VGMSTREAM_DIR}/vgmstream-cli.exe")
        message(FATAL_ERROR "RESKATE_VGMSTREAM_DIR must contain vgmstream-cli.exe")
    endif()
    add_custom_command(TARGET reskate_studio_app POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${RESKATE_VGMSTREAM_DIR}"
            "$<TARGET_FILE_DIR:reskate_studio_app>/Native/Audio"
        VERBATIM)
endif()
