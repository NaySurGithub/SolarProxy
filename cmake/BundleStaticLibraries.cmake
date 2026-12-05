
function(_solar_collect_static_libraries target)
    get_target_property(aliased ${target} ALIASED_TARGET)
    if(aliased)
        set(target ${aliased})
    endif()
    get_property(seen GLOBAL PROPERTY _solar_bundle_seen)
    if(target IN_LIST seen)
        return()
    endif()
    set_property(GLOBAL APPEND PROPERTY _solar_bundle_seen ${target})

    get_target_property(type ${target} TYPE)
    if(type STREQUAL "STATIC_LIBRARY")
        set_property(GLOBAL APPEND PROPERTY _solar_bundle_files "$<TARGET_FILE:${target}>")
    endif()

    set(links)
    if(NOT type STREQUAL "INTERFACE_LIBRARY")
        get_target_property(direct ${target} LINK_LIBRARIES)
        if(direct)
            list(APPEND links ${direct})
        endif()
    endif()
    get_target_property(interface ${target} INTERFACE_LINK_LIBRARIES)
    if(interface)
        list(APPEND links ${interface})
    endif()

    foreach(link IN LISTS links)
        string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" link "${link}")
        if(TARGET ${link})
            _solar_collect_static_libraries(${link})
        endif()
    endforeach()
endfunction()

function(solar_bundle_static_libraries target name)
    set_property(GLOBAL PROPERTY _solar_bundle_seen "")
    set_property(GLOBAL PROPERTY _solar_bundle_files "")
    _solar_collect_static_libraries(${target})
    get_property(files GLOBAL PROPERTY _solar_bundle_files)

    if(MSVC)
        set(output "${CMAKE_BINARY_DIR}/${name}.lib")
        set(merge "${CMAKE_AR}" /NOLOGO "/OUT:${output}" ${files})
    elseif(APPLE)
        set(output "${CMAKE_BINARY_DIR}/lib${name}.a")
        set(merge libtool -static -no_warning_for_no_symbols -o "${output}" ${files})
    else()
        set(output "${CMAKE_BINARY_DIR}/lib${name}.a")
        set(script "${CMAKE_BINARY_DIR}/${name}.mri")
        list(TRANSFORM files PREPEND "ADDLIB " OUTPUT_VARIABLE additions)
        list(JOIN additions "\n" additions)
        file(GENERATE OUTPUT "${script}" CONTENT "CREATE ${output}\n${additions}\nSAVE\nEND\n")
        set(merge "${CMAKE_COMMAND}" -E rm -f "${output}"
            COMMAND "${CMAKE_COMMAND}" "-DAR=${CMAKE_AR}" "-DSCRIPT=${script}"
                -P "${CMAKE_SOURCE_DIR}/cmake/RunArScript.cmake")
    endif()

    add_custom_command(OUTPUT "${output}"
        COMMAND ${merge}
        DEPENDS ${files}
        COMMENT "Bundling ${target} and its static dependencies into ${output}"
        VERBATIM
        COMMAND_EXPAND_LISTS)
    add_custom_target(SolarEngineBundle ALL DEPENDS "${output}")
endfunction()
