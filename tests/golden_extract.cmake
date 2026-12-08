if(NOT IS_DIRECTORY "${GAME_ROOT}" OR NOT EXISTS "${STUDIO_EXE}" OR NOT DEFINED OUTPUT_DIR)
    message(FATAL_ERROR "Set GAME_ROOT, STUDIO_EXE, and OUTPUT_DIR to run the golden extraction checks.")
endif()
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

# Reference CLI totals for the encrypted base archive.
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-info "${GAME_ROOT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 15
)
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL "files=134\nbytes=732884\n")
    message(FATAL_ERROR "InitFS totals differ from the reference CLI (${result}): ${stdout}${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" initfs-info "${GAME_ROOT}" --list
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 15
)
string(REGEX MATCHALL "\n[0-9]+\t[^\n]+" initfs_entries "${stdout}")
list(LENGTH initfs_entries initfs_entry_count)
if(NOT result STREQUAL "0" OR NOT initfs_entry_count EQUAL 134 OR
   NOT stdout MATCHES "\n420\tstripped_database[.]dbmanifest\n")
    message(FATAL_ERROR "Unexpected InitFS inventory (${result}): ${stdout}${stderr}")
endif()

# Stage a replacement in the test output tree and reopen it with the shipped key.
set(source_initfs "${GAME_ROOT}/Data/initfs_win32")
file(SHA256 "${source_initfs}" source_hash)
set(stage_root "${OUTPUT_DIR}/initfs-stage")
set(staged_initfs "${stage_root}/Patch/initfs_win32")
set(reopen_root "${stage_root}/reopen")
set(replacement "${stage_root}/replacement.bin")
file(MAKE_DIRECTORY "${reopen_root}/Data")
file(REMOVE "${staged_initfs}" "${reopen_root}/Data/initfs_win32" "${reopen_root}/Skate.exe")
file(WRITE "${replacement}" "test")
string(REPLACE "bytes=732884\n" "bytes=732468\n" expected_inventory "${stdout}")
string(REPLACE "\n420\tstripped_database.dbmanifest\n" "\n4\tstripped_database.dbmanifest\n"
    expected_inventory "${expected_inventory}")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage "${GAME_ROOT}" "${stage_root}"
        stripped_database.dbmanifest "${replacement}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 15
)
if(NOT result STREQUAL "0" OR NOT EXISTS "${staged_initfs}")
    message(FATAL_ERROR "Could not stage the InitFS replacement (${result}): ${stdout}${stderr}")
endif()
file(SHA256 "${source_initfs}" source_hash_after_stage)
if(NOT source_hash_after_stage STREQUAL source_hash)
    message(FATAL_ERROR "InitFS staging modified the installed archive")
endif()
file(CREATE_LINK "${GAME_ROOT}/Skate.exe" "${reopen_root}/Skate.exe" COPY_ON_ERROR)
file(CREATE_LINK "${staged_initfs}" "${reopen_root}/Data/initfs_win32" COPY_ON_ERROR)
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-info "${reopen_root}" --list
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 15
)
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL expected_inventory)
    message(FATAL_ERROR "Unexpected staged InitFS inventory (${result}): ${stdout}${stderr}")
endif()
# Stage the same edit from a saved project after changing its original input.
file(SHA256 "${staged_initfs}" direct_stage_hash)
set(saved_project "${stage_root}/initfs.fbproject")
file(REMOVE "${reopen_root}/Data/initfs_win32" "${staged_initfs}" "${saved_project}")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-project-set
        "${CMAKE_CURRENT_LIST_DIR}/golden/single-ebx.fbproject" "${saved_project}"
        stripped_database.dbmanifest "${replacement}"
    TIMEOUT 15
    COMMAND_ERROR_IS_FATAL ANY
)
file(WRITE "${replacement}" "changed after saving")
execute_process(
    COMMAND "${STUDIO_EXE}" initfs-stage-project "${GAME_ROOT}" "${stage_root}" "${saved_project}"
    TIMEOUT 15
    COMMAND_ERROR_IS_FATAL ANY
)
file(SHA256 "${staged_initfs}" project_stage_hash)
if(NOT project_stage_hash STREQUAL direct_stage_hash)
    message(FATAL_ERROR "Saved project and direct staging produced different InitFS archives")
endif()
file(SHA256 "${source_initfs}" source_hash_after_stage)
if(NOT source_hash_after_stage STREQUAL source_hash)
    message(FATAL_ERROR "Saved project staging modified the installed InitFS archive")
endif()
file(REMOVE "${reopen_root}/Skate.exe" "${staged_initfs}" "${replacement}" "${saved_project}")

# Reference CLI assets output includes manifest entries whose TOCs are absent.
execute_process(
    COMMAND "${STUDIO_EXE}" assets "${GAME_ROOT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 60
)
set(expected_counts "superbundles=24\nbundles=6056\nebx=185301\nresources=145459\nchunks=98524\n")
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL expected_counts)
    message(FATAL_ERROR "Asset counts differ from the reference CLI (${result}).\nExpected:\n${expected_counts}Got:\n${stdout}${stderr}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" find-name "${GAME_ROOT}" globalgraphicsqualitychangedevent
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 60
)
if(NOT result STREQUAL "0" OR
   NOT stdout STREQUAL "ebx globals/dingo/globalgraphicsqualitychangedevent\nmatches=1\n")
    message(FATAL_ERROR "Name search differs from the reference CLI (${result}): ${stdout}${stderr}")
endif()

function(check_golden kind name fixture)
    set(reference "${CMAKE_CURRENT_LIST_DIR}/golden/${fixture}")
    set(output "${OUTPUT_DIR}/${fixture}")
    execute_process(
        COMMAND "${STUDIO_EXE}" extract "${GAME_ROOT}" "${kind}" "${name}" "${output}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
        TIMEOUT 60
    )
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Could not extract ${name} (${result}): ${stdout}${stderr}")
    endif()

    file(SIZE "${output}" actual_size)
    file(SIZE "${reference}" expected_size)
    file(SHA256 "${output}" actual_hash)
    file(SHA256 "${reference}" expected_hash)
    if(NOT actual_size EQUAL expected_size OR NOT actual_hash STREQUAL expected_hash)
        message(FATAL_ERROR "${name} differs from ${fixture}\nExpected ${expected_size} bytes, SHA-256 ${expected_hash}\nGot ${actual_size} bytes, SHA-256 ${actual_hash}")
    endif()
    if(kind STREQUAL "res")
        file(READ "${reference}" prefix LIMIT 32 HEX)
        set(expected "${stdout}prefix_hex=${prefix}\n")
        execute_process(
            COMMAND "${STUDIO_EXE}" res-info "${GAME_ROOT}" "${name}"
            RESULT_VARIABLE result
            OUTPUT_VARIABLE stdout
            ERROR_VARIABLE stderr
            TIMEOUT 60
        )
        if(NOT result STREQUAL "0" OR NOT stdout STREQUAL expected OR NOT stderr STREQUAL "")
            message(FATAL_ERROR "Unexpected RES inspection result (${result}): ${stdout}${stderr}")
        endif()
    endif()
    message(STATUS "${fixture} matches (${actual_size} bytes)")
endfunction()

check_golden(ebx globals/dingo/globalgraphicsqualitychangedevent globalgraphicsqualitychangedevent.ebx)
execute_process(
    COMMAND "${STUDIO_EXE}" ebx "${GAME_ROOT}" globals/dingo/globalgraphicsqualitychangedevent
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 60
)
# Payload offsets and lengths from the reference Studio's raw EBX export.
string(CONCAT expected_ebx
    "name=globals/dingo/globalgraphicsqualitychangedevent\n"
    "decoded=1894\n"
    "chunk=EBXD offset=20 size=362\n"
    "chunk=EFIX offset=390 size=176\n"
    "chunk=EBXX offset=574 size=40\n"
    "chunk=RFL2 offset=622 size=1271\n"
)
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL expected_ebx)
    message(FATAL_ERROR "EBX chunk table differs from the golden export (${result}): ${stdout}${stderr}")
endif()

check_golden(res _examples/rendering/easc_refenv/textures/frostbite/easc_refasset_frostbite_logo_color
             easc_refasset_frostbite_logo_color.res)

function(check_chunk guid encoded decoded)
    execute_process(
        COMMAND "${STUDIO_EXE}" extract "${GAME_ROOT}" chunk "${guid}" "${OUTPUT_DIR}/${guid}.chunk"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
        TIMEOUT 60
    )
    if(NOT result STREQUAL "0" OR NOT stdout MATCHES "encoded=${encoded}\ndecoded=${decoded}\n")
        message(FATAL_ERROR "Chunk ${guid} differs from the reference CLI (${result}): ${stdout}${stderr}")
    endif()
    file(SIZE "${OUTPUT_DIR}/${guid}.chunk" size)
    if(NOT size EQUAL decoded)
        message(FATAL_ERROR "Chunk ${guid} exported ${size} bytes. Expected ${decoded}.")
    endif()
endfunction()

# Reference CLI read sizes for a TOC chunk and a bundle-local chunk.
check_chunk(a5a1584e-cc23-6d38-c40c-393fc3278c2b 2521 4096)
check_chunk(6be1869f-a91d-c76f-8893-e39cbc959761 6296 87400)
