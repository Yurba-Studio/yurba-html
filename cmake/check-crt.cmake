# cmake -DFILE=<exe or dll> -DDUMPBIN=<dumpbin.exe> -DCRT=<names, separated by commas> -P check-crt.cmake
# Stops the build when the file needs a CRT DLL that isn't copied next to it: here it would start with Windows' own copy.
execute_process(COMMAND ${DUMPBIN} /nologo /dependents ${FILE} OUTPUT_VARIABLE _out RESULT_VARIABLE _code)
if(NOT _code EQUAL 0)
    message(FATAL_ERROR "dumpbin could not read ${FILE}:\n${_out}")
endif()
string(TOLOWER "${_out}" _out)
string(REGEX MATCHALL "(msvcp|vcruntime|concrt)[0-9][0-9a-z_]*\\.dll" _needed "${_out}")
string(REPLACE "," ";" _crt "${CRT}")
foreach(_dll ${_needed})
    if(NOT _dll IN_LIST _crt)
        message(FATAL_ERROR "${FILE} needs ${_dll}: add it to YURBA_CRT_EXTRA before YurbaCommon.cmake is included")
    endif()
endforeach()
