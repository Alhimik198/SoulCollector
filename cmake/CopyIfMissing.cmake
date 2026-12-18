# Usage: cmake -DSRC=<file> -DDST=<file> -P CopyIfMissing.cmake
if(NOT EXISTS "${DST}")
    file(COPY_FILE "${SRC}" "${DST}")
    message(STATUS "Copied ${SRC} -> ${DST}")
else()
    message(STATUS "Kept existing ${DST} (set SC_DEPLOY_OVERWRITE_INI=ON to overwrite)")
endif()
