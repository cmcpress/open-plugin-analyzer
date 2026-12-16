# SPDX-License-Identifier: AGPL-3.0-only
foreach(mode IN ITEMS "argument with spaces" "crash" "hang")
  if(mode STREQUAL "hang")
    set(ms 200)
    set(expected 124)
  elseif(mode STREQUAL "crash")
    set(ms 5000)
    set(expected 37)
  else()
    set(ms 5000)
    set(expected 0)
  endif()
  execute_process(COMMAND "${SUPERVISOR}" "${ms}" "${FIXTURE}" "${mode}"
    RESULT_VARIABLE code TIMEOUT 12)
  if(NOT "${code}" STREQUAL "${expected}")
    message(FATAL_ERROR "Worker ${mode}: expected ${expected}, got ${code}")
  endif()
endforeach()

# A longer Deep Capture allowance must be accepted without waiting for it.
foreach(ms IN ITEMS 1800000 4140000 4500000 21600000)
  execute_process(COMMAND "${SUPERVISOR}" "${ms}" "${FIXTURE}" "argument with spaces"
    RESULT_VARIABLE code TIMEOUT 6)
  if(NOT "${code}" STREQUAL "0")
    message(FATAL_ERROR "Extended worker deadline ${ms} rejected: ${code}")
  endif()
endforeach()
execute_process(COMMAND "${SUPERVISOR}" 21600001 "${FIXTURE}" "argument with spaces"
  RESULT_VARIABLE code TIMEOUT 6)
if(NOT "${code}" STREQUAL "2")
  message(FATAL_ERROR "Unbounded timeout accepted: ${code}")
endif()

set(flag "${CMAKE_CURRENT_BINARY_DIR}/opa-supervisor-cancel.flag")
file(REMOVE "${flag}")
execute_process(COMMAND "${SUPERVISOR}" 21600000 --cancel-file "${flag}" "${FIXTURE}" cancel "${flag}"
  RESULT_VARIABLE code TIMEOUT 6)
if(NOT "${code}" STREQUAL "130")
  message(FATAL_ERROR "Worker cancellation failed: ${code}")
endif()
execute_process(COMMAND "${SUPERVISOR}" 10000 --cancel-file "${flag}" "${FIXTURE}" hang
  RESULT_VARIABLE code TIMEOUT 6)
file(REMOVE "${flag}")
if(NOT "${code}" STREQUAL "130")
  message(FATAL_ERROR "Pre-launch cancellation failed: ${code}")
endif()

set(output "${CMAKE_CURRENT_BINARY_DIR}/opa-supervisor-output.log")
file(REMOVE "${output}")
execute_process(COMMAND "${SUPERVISOR}" 5000 --output-file "${output}" "${FIXTURE}" "argument with spaces"
  RESULT_VARIABLE code TIMEOUT 8)
if(NOT "${code}" STREQUAL "0" OR NOT EXISTS "${output}")
  message(FATAL_ERROR "Worker output redirection failed: ${code}")
endif()
file(READ "${output}" data)
file(REMOVE "${output}")
if(NOT data MATCHES "fixture output")
  message(FATAL_ERROR "Missing redirected worker output: ${data}")
endif()

