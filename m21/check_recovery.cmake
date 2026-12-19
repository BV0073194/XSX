# Verify the actual CLI, including its exit status. Never accept a stale success log.
execute_process(COMMAND "${APP}" xbox-boot "${MEDIA}" RESULT_VARIABLE result
                OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 45)
if(NOT "${result}" STREQUAL "10" OR NOT log MATCHES "Staging verified" OR
   NOT log MATCHES "No Xbox executable authorized or entered" OR
   log MATCHES "Xbox OS kernel (authenticated|executing)")
  message(FATAL_ERROR "Unexpected recovery decision ${result}: ${log} ${err}")
endif()
execute_process(COMMAND "${APP}" xbox-boot "${MEDIA}" --public-key "${INVALID_KEY}"
                RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE err TIMEOUT 45)
if(NOT "${result}" STREQUAL "9" OR NOT err MATCHES "Cannot import" OR log MATCHES "Staging verified")
  message(FATAL_ERROR "Invalid comparison key accepted or unexpected error ${result}: ${log} ${err}")
endif()
