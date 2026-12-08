execute_process(
    COMMAND "${FIXTURE_EXE}" "${FIXTURE_ROOT}" --extraction-fixture
    RESULT_VARIABLE result
    TIMEOUT 10
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Could not create extraction fixture: ${result}")
endif()

set(initfs_source "${FIXTURE_ROOT}/Data/initfs_win32")
set(initfs_output "${FIXTURE_ROOT}/edited-initfs")
set(initfs_input "${FIXTURE_ROOT}/replacement payload.bin")
file(SHA256 "${initfs_source}" source_before)
file(REMOVE "${initfs_output}")
file(WRITE "${initfs_input}" "replacement")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-replace "${FIXTURE_ROOT}" scripts/one.lua
        "${initfs_input}" "${initfs_output}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Could not export edited InitFS (${result}): ${stderr}")
endif()
file(SHA256 "${initfs_output}" edited_hash)
file(SHA256 "${FIXTURE_ROOT}/expected-initfs" expected_hash)
if(NOT edited_hash STREQUAL expected_hash)
    message(FATAL_ERROR "Edited InitFS differs from the expected archive")
endif()

set(batch_output "${FIXTURE_ROOT}/batch-initfs")
set(empty_input "${FIXTURE_ROOT}/empty payload.bin")
file(REMOVE "${batch_output}")
file(WRITE "${empty_input}" "")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-replace "${FIXTURE_ROOT}" scripts/one.lua
        "${initfs_input}" "${batch_output}" scripts/two.lua "${empty_input}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Could not export batch InitFS edit (${result}): ${stderr}")
endif()
file(SHA256 "${batch_output}" batch_hash)
file(SHA256 "${FIXTURE_ROOT}/expected-batch-initfs" expected_batch_hash)
if(NOT batch_hash STREQUAL expected_batch_hash)
    message(FATAL_ERROR "Batch InitFS differs from the expected archive")
endif()

set(staging_root "${FIXTURE_ROOT}/initfs staging")
set(staged_archive "${staging_root}/Patch/initfs_win32")
file(MAKE_DIRECTORY "${staging_root}")
file(REMOVE "${staged_archive}")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage "${FIXTURE_ROOT}" "${staging_root}"
        scripts/missing.lua "${initfs_input}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
if(NOT result STREQUAL "1" OR NOT stderr MATCHES "InitFS entry not found" OR EXISTS "${staged_archive}")
    message(FATAL_ERROR "Invalid InitFS edit reached staging (${result}): ${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage "${FIXTURE_ROOT}" "${staging_root}"
        scripts/one.lua "${initfs_input}" scripts/two.lua "${empty_input}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Could not stage InitFS edits (${result}): ${stderr}")
endif()
file(SHA256 "${staged_archive}" staged_hash)
if(NOT staged_hash STREQUAL expected_batch_hash)
    message(FATAL_ERROR "Staged InitFS differs from the expected batch archive")
endif()

set(base_project "${FIXTURE_ROOT}/base.fbproject")
set(saved_project "${FIXTURE_ROOT}/initfs.fbproject")
execute_process(
    COMMAND "${PROJECT_FIXTURE_EXE}" "${EBX_FIXTURE}" "${base_project}"
    TIMEOUT 10
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-project-set "${base_project}" "${saved_project}"
        scripts/one.lua "${initfs_input}" scripts/two.lua "${empty_input}"
    TIMEOUT 10
    COMMAND_ERROR_IS_FATAL ANY
)
file(WRITE "${initfs_input}" "different")
set(project_staging "${FIXTURE_ROOT}/project staging")
file(MAKE_DIRECTORY "${project_staging}")
file(REMOVE "${project_staging}/Patch/initfs_win32")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage-project "${FIXTURE_ROOT}" "${project_staging}" "${saved_project}"
    TIMEOUT 10
    COMMAND_ERROR_IS_FATAL ANY
)
file(SHA256 "${project_staging}/Patch/initfs_win32" saved_project_hash)
if(NOT saved_project_hash STREQUAL expected_batch_hash)
    message(FATAL_ERROR "Staged archive differs from the expected saved InitFS edits.")
endif()
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage "${FIXTURE_ROOT}" "${staging_root}"
        scripts/one.lua "${initfs_input}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
file(SHA256 "${staged_archive}" staged_after)
if(NOT result STREQUAL "1" OR NOT staged_after STREQUAL staged_hash)
    message(FATAL_ERROR "Existing staged archive was not protected (${result}): ${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage "${FIXTURE_ROOT}" "${FIXTURE_ROOT}/."
        scripts/one.lua "${initfs_input}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
if(NOT result STREQUAL "1" OR NOT stderr MATCHES "separate from the game installation" OR
   EXISTS "${FIXTURE_ROOT}/Patch/initfs_win32")
    message(FATAL_ERROR "Game installation was not protected (${result}): ${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" initfs-replace "${FIXTURE_ROOT}" scripts/one.lua
        "${initfs_input}" "${initfs_output}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
file(SHA256 "${initfs_output}" edited_after)
if(NOT result STREQUAL "1" OR NOT edited_after STREQUAL edited_hash)
    message(FATAL_ERROR "Existing InitFS output was not protected (${result}): ${stderr}")
endif()

set(missing_output "${FIXTURE_ROOT}/missing-initfs")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-replace "${FIXTURE_ROOT}" scripts/missing.lua
        "${initfs_input}" "${missing_output}"
    RESULT_VARIABLE result ERROR_VARIABLE stderr TIMEOUT 10
)
file(SHA256 "${initfs_source}" source_after)
if(NOT result STREQUAL "1" OR NOT stderr MATCHES "InitFS entry not found" OR
   EXISTS "${missing_output}" OR NOT source_after STREQUAL source_before)
    message(FATAL_ERROR "Unexpected missing InitFS entry result (${result}): ${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" res-info "${FIXTURE_ROOT}" --patch
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10
)
if(NOT result STREQUAL "2" OR NOT stdout STREQUAL "" OR
   NOT stderr STREQUAL "usage: ReSkateStudio res-info <game-root> <asset> [--patch]\n")
    message(FATAL_ERROR "Unexpected RES inspection usage result (${result}): ${stdout}${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" assets "${FIXTURE_ROOT}" --patch
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10
)
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL "superbundles=2\nbundles=2\nebx=1\nresources=0\nchunks=2\n")
    message(FATAL_ERROR "Unexpected asset index result (${result}): ${stdout}${stderr}")
endif()

set(chunk_output "${FIXTURE_ROOT}/chunk.bin")
execute_process(
    COMMAND "${STUDIO_EXE}" extract "${FIXTURE_ROOT}" chunk
        00000000-0000-0000-0000-000000000001 "${chunk_output}" --patch
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10
)
if(NOT result STREQUAL "0" OR NOT stdout MATCHES "encoded=23\ndecoded=15\n")
    message(FATAL_ERROR "Unexpected winning chunk result (${result}): ${stdout}${stderr}")
endif()
file(READ "${chunk_output}" bytes)
if(NOT bytes STREQUAL "patch TOC chunk")
    message(FATAL_ERROR "Chunk extraction returned the wrong bytes")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" read "${FIXTURE_ROOT}" chunk 00000000-0000-0000-0000-000000000002 --patch
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10
)
if(NOT result STREQUAL "1" OR NOT stderr STREQUAL "error: chunk removed from this game layer\n")
    message(FATAL_ERROR "Unexpected removed chunk result (${result}): ${stdout}${stderr}")
endif()

function(check_find_name query expected output)
    execute_process(
        COMMAND "${STUDIO_EXE}" find-name "${FIXTURE_ROOT}" "${query}" ${ARGN}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
        TIMEOUT 10
    )
    if(NOT result STREQUAL expected OR NOT "${stdout}${stderr}" STREQUAL output)
        message(FATAL_ERROR "Unexpected name search result (${result}): ${stdout}${stderr}")
    endif()
endfunction()

check_find_name("amp" 0 "ebx example\nmatches=1\n" 0)
check_find_name("EXAMPLE" 0 "matches=0\n")
check_find_name("example" 1 "error: invalid match limit\n" invalid)

function(run_extract root output expected_code diagnostic)
    execute_process(
        COMMAND "${STUDIO_EXE}" extract "${root}" ebx EXAMPLE "${output}" ${ARGN}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
        TIMEOUT 10
    )
    if(NOT result STREQUAL expected_code OR NOT "${stdout}${stderr}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "Unexpected extraction result (${result}): ${stdout}${stderr}")
    endif()
endfunction()

set(output "${FIXTURE_ROOT}/asset.ebx")
run_extract("${FIXTURE_ROOT}" "${output}" 0 "decoded=10")
file(READ "${output}" bytes)
if(NOT bytes STREQUAL "base asset")
    message(FATAL_ERROR "Base extraction returned the wrong bytes")
endif()

run_extract("${FIXTURE_ROOT}" "${output}" 0 "decoded=11" --patch)
file(READ "${output}" bytes)
if(NOT bytes STREQUAL "patch asset")
    message(FATAL_ERROR "Patch extraction returned the wrong bytes")
endif()

run_extract("${FIXTURE_ROOT}/broken" "${output}" 1 "range exceeds archive")
file(READ "${output}" bytes)
if(NOT bytes STREQUAL "patch asset")
    message(FATAL_ERROR "A failed extraction changed the existing output")
endif()

if(CAS_CODECS)
    foreach(codec IN ITEMS zlib lz4 zstd)
        run_extract("${FIXTURE_ROOT}/${codec}" "${output}" 0 "decoded=10")
        file(READ "${output}" bytes)
        if(NOT bytes STREQUAL "base asset")
            message(FATAL_ERROR "${codec} extraction returned the wrong bytes")
        endif()
    endforeach()
    run_extract("${FIXTURE_ROOT}/zstd-wrong-size" "${output}" 1 "Zstandard CAS decompression failed")
endif()
