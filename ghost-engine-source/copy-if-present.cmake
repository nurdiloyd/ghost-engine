# Copies SOURCE_FILE into DESTINATION_DIR when it exists, and does nothing
# when it does not: a POST_BUILD step for a file only some trees write
# (development-data.txt, Windows alone).
if(EXISTS "${SOURCE_FILE}")
    file(COPY "${SOURCE_FILE}" DESTINATION "${DESTINATION_DIR}")
endif()
