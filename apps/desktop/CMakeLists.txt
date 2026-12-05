file(GLOB_RECURSE SOLAR_DESKTOP_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE SOLAR_DESKTOP_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")

add_executable(SolarProxy ${SOLAR_DESKTOP_SOURCES} ${SOLAR_DESKTOP_HEADERS})
target_include_directories(SolarProxy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(SolarProxy PRIVATE Solar::Core Solar::Features)
solar_enable_warnings(SolarProxy)
set_target_properties(SolarProxy PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(WIN32)
    target_compile_definitions(SolarProxy PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
