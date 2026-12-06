add_test(
    NAME studio_cli_entry
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_entry.cmake"
)

add_executable(asset_browser_test asset_browser.cpp)
target_link_libraries(asset_browser_test PRIVATE reskate::studio)
add_test(NAME studio_asset_browser COMMAND asset_browser_test)

add_executable(sdk_toc_test sdk_toc.cpp)
target_link_libraries(sdk_toc_test PRIVATE reskate::sdk)
add_test(NAME sdk_toc_reader COMMAND sdk_toc_test "${CMAKE_CURRENT_BINARY_DIR}/toc-fixtures")

add_test(
    NAME studio_cli_extract
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        "-DFIXTURE_EXE=$<TARGET_FILE:sdk_toc_test>"
        "-DFIXTURE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/extraction-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_extract.cmake"
)

set(RESKATE_GOLDEN_GAME_ROOT "" CACHE PATH "Game installation matching the Studio golden exports")
if(RESKATE_GOLDEN_GAME_ROOT)
    add_test(
        NAME studio_golden_extract
        COMMAND ${CMAKE_COMMAND}
            "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
            "-DGAME_ROOT=${RESKATE_GOLDEN_GAME_ROOT}"
            "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/golden-extract"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/golden_extract.cmake"
    )
endif()

add_executable(ebx_project_test ebx_project.cpp)
target_link_libraries(ebx_project_test PRIVATE reskate::modding)
add_test(NAME modding_ebx_project COMMAND ebx_project_test
    "${CMAKE_CURRENT_SOURCE_DIR}/golden/globalgraphicsqualitychangedevent.ebx"
    "${CMAKE_CURRENT_BINARY_DIR}/ebx-project-test.fbproject")

set(RESKATE_GOLDEN_EBX_PROJECT "" CACHE FILEPATH "Reference-compatible EBX-only project")
if(RESKATE_GOLDEN_EBX_PROJECT)
    add_test(NAME studio_golden_ebx_project COMMAND ebx_project_test
        "${CMAKE_CURRENT_SOURCE_DIR}/golden/globalgraphicsqualitychangedevent.ebx"
        "${CMAKE_CURRENT_BINARY_DIR}/golden-ebx-project.fbproject"
        "${RESKATE_GOLDEN_EBX_PROJECT}")
endif()
