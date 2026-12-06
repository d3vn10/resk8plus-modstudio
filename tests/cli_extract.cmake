execute_process(
    COMMAND "${FIXTURE_EXE}" "${FIXTURE_ROOT}" --extraction-fixture
    RESULT_VARIABLE result
    TIMEOUT 10
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Could not create extraction fixture: ${result}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" assets "${FIXTURE_ROOT}" --patch
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10
)
if(NOT result STREQUAL "0" OR NOT stdout STREQUAL "superbundles=2\nbundles=2\nebx=1\nresources=0\nchunks=0\n")
    message(FATAL_ERROR "Unexpected asset index result (${result}): ${stdout}${stderr}")
endif()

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
