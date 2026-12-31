execute_process(COMMAND "${program}" "${mode}" RESULT_VARIABLE status ERROR_VARIABLE output)
if(status EQUAL 0 OR NOT output MATCHES "AddressSanitizer: use-after-poison")
    message(FATAL_ERROR "Falta el diagnóstico de ASan tras ${mode} (${status})\n${output}")
endif()
