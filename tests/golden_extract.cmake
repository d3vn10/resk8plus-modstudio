if(NOT IS_DIRECTORY "${GAME_ROOT}" OR NOT EXISTS "${STUDIO_EXE}" OR NOT DEFINED OUTPUT_DIR)
    message(FATAL_ERROR "Set GAME_ROOT, STUDIO_EXE, and OUTPUT_DIR to run the golden extraction checks.")
endif()
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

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
