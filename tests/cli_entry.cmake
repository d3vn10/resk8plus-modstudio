execute_process(
    COMMAND "${STUDIO_EXE}" --help
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    TIMEOUT 10
)
if(NOT result STREQUAL "2" OR NOT output MATCHES "^usage: ReSkateStudio" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected help result (${result}): ${output}\n${error}")
endif()

execute_process(
    COMMAND "${STUDIO_EXE}" "unknown command"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    TIMEOUT 10
)
if(NOT result STREQUAL "2" OR NOT output MATCHES "^usage: ReSkateStudio"
   OR NOT error MATCHES "^unknown command: unknown command")
    message(FATAL_ERROR "Unexpected dispatch result (${result}): ${output}\n${error}")
endif()
