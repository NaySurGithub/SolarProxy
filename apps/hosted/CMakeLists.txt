file(GLOB_RECURSE SOLAR_HOSTED_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE SOLAR_HOSTED_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")

add_executable(SolarHosted ${SOLAR_HOSTED_SOURCES} ${SOLAR_HOSTED_HEADERS})
target_include_directories(SolarHosted PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(SolarHosted PRIVATE Solar::Core Solar::Features SolarMariaDB)
solar_enable_warnings(SolarHosted)
set_target_properties(SolarHosted PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(WIN32)
    target_compile_definitions(SolarHosted PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
