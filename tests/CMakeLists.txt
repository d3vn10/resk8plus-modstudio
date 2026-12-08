add_test(
    NAME studio_cli_entry
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_entry.cmake"
)

add_executable(asset_browser_test asset_browser.cpp)
target_link_libraries(asset_browser_test PRIVATE reskate::studio)
add_test(NAME studio_asset_browser COMMAND asset_browser_test)

add_test(
    NAME studio_cli_deploy
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/deploy-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_deploy.cmake"
)

add_executable(sdk_toc_test sdk_toc.cpp)
target_link_libraries(sdk_toc_test PRIVATE reskate::sdk)
if(RESKATE_ENABLE_CAS_CODECS)
    target_link_libraries(sdk_toc_test PRIVATE reskate_cas_codecs)
endif()
add_test(NAME sdk_toc_reader COMMAND sdk_toc_test "${CMAKE_CURRENT_BINARY_DIR}/toc-fixtures")

set(RESKATE_GOLDEN_COMPACT_GAME_ROOT "" CACHE PATH "Older Skate installation using the legacy compact catalog")
if(RESKATE_GOLDEN_COMPACT_GAME_ROOT)
    add_test(NAME sdk_golden_compact_layout
        COMMAND sdk_toc_test "${RESKATE_GOLDEN_COMPACT_GAME_ROOT}" --expect-compact-layout)
endif()

add_test(
    NAME studio_cli_extract
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        "-DFIXTURE_EXE=$<TARGET_FILE:sdk_toc_test>"
        "-DFIXTURE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/extraction-fixtures"
        "-DPROJECT_FIXTURE_EXE=$<TARGET_FILE:ebx_project_test>"
        "-DEBX_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/golden/globalgraphicsqualitychangedevent.ebx"
        "-DCAS_CODECS=${RESKATE_ENABLE_CAS_CODECS}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_extract.cmake"
)

add_test(
    NAME studio_asset_cache
    COMMAND ${CMAKE_COMMAND}
        "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
        "-DFIXTURE_EXE=$<TARGET_FILE:sdk_toc_test>"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/asset-cache-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/asset_cache.cmake"
)

set(RESKATE_GOLDEN_GAME_ROOT "" CACHE PATH "Game installation matching the Studio golden exports")
if(RESKATE_GOLDEN_GAME_ROOT)
    add_executable(sdk_texture_test texture.cpp)
    target_link_libraries(sdk_texture_test PRIVATE reskate::sdk)
    add_test(NAME sdk_golden_texture COMMAND sdk_texture_test "${RESKATE_GOLDEN_GAME_ROOT}")
    set_tests_properties(sdk_golden_texture PROPERTIES TIMEOUT 30)
    add_test(
        NAME studio_golden_mesh
        COMMAND ${CMAKE_COMMAND}
            "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
            "-DGAME_ROOT=${RESKATE_GOLDEN_GAME_ROOT}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/golden_mesh.cmake"
    )
    set_tests_properties(studio_golden_mesh PROPERTIES TIMEOUT 30)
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

set(RESKATE_GOLDEN_REFERENCE_CLI "" CACHE FILEPATH "Reference Studio CLI for FBMOD verification")
if(RESKATE_GOLDEN_GAME_ROOT AND RESKATE_GOLDEN_REFERENCE_CLI)
    add_test(NAME studio_golden_fbmod_export
        COMMAND ${CMAKE_COMMAND}
            "-DSTUDIO_EXE=$<TARGET_FILE:reskate_studio_app>"
            "-DREFERENCE_CLI=${RESKATE_GOLDEN_REFERENCE_CLI}"
            "-DPROJECT_FIXTURE_EXE=$<TARGET_FILE:ebx_project_test>"
            "-DGAME_ROOT=${RESKATE_GOLDEN_GAME_ROOT}"
            "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/golden-fbmod"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/fbmod_export.cmake")
endif()
