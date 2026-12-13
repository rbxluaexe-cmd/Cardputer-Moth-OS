message(STATUS "JANUS project_include: subtype=${JANUS_APP_SUBTYPE}")
# ESP-IDF checks an app binary against the SMALLEST app partition in the table (here the 1.5 MB menu slot).
# JANUS apps each live in their own slot (menu = factory 1.5 MB, school = ota_0 2 MB, studio = ota_1 3.5 MB),
# so an app that sets JANUS_APP_SUBTYPE before project() is checked against its own slot instead.
# CMake keeps the previous definition of a redefined function as _<name>, which is what we call.
if(COMMAND partition_table_add_check_size_target AND NOT COMMAND _janus_check_size_wrapped)
    function(_janus_check_size_wrapped)
    endfunction()
    function(partition_table_add_check_size_target target_name)
        cmake_parse_arguments(JX "" "PARTITION_TYPE;PARTITION_SUBTYPE;BINARY_PATH" "DEPENDS" ${ARGN})
        if(JANUS_APP_SUBTYPE AND "${JX_PARTITION_TYPE}" STREQUAL "app" AND NOT JX_PARTITION_SUBTYPE)
            _partition_table_add_check_size_target(${target_name} DEPENDS ${JX_DEPENDS}
                BINARY_PATH ${JX_BINARY_PATH} PARTITION_TYPE app PARTITION_SUBTYPE ${JANUS_APP_SUBTYPE})
        else()
            _partition_table_add_check_size_target(${ARGV})
        endif()
    endfunction()
else()
    message(WARNING "JANUS: partition_table's check function not defined yet; app size checked against the smallest slot")
endif()
