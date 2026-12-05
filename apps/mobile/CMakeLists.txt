file(GLOB_RECURSE SOLAR_MOBILE_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/api/*.cpp"
)
file(GLOB_RECURSE SOLAR_MOBILE_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")

set(SOLAR_MOBILE_SOURCES ${SOLAR_MOBILE_ENGINE_SOURCES} ${SOLAR_MOBILE_HEADERS})

if(ANDROID)
    add_library(SolarMobile SHARED ${SOLAR_MOBILE_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/src/android/JniBridge.cpp")
    set_target_properties(SolarMobile PROPERTIES OUTPUT_NAME solarmobile)
    target_link_libraries(SolarMobile PRIVATE log)
    target_link_options(SolarMobile PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--gc-sections")
elseif(IOS)
    enable_language(OBJCXX)
    set(SOLAR_MOBILE_PUBLIC_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/ios/include/SolarMobile/SolarMobile.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/ios/include/SolarMobile/Mobileapi.objc.h"
    )
    set(SOLAR_MOBILE_MODULE_MAP "${CMAKE_CURRENT_SOURCE_DIR}/ios/module.modulemap")
    add_library(SolarMobile SHARED ${SOLAR_MOBILE_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/ios/src/MobileapiEngine.mm"
        ${SOLAR_MOBILE_PUBLIC_HEADERS} ${SOLAR_MOBILE_MODULE_MAP})
    set_source_files_properties(${SOLAR_MOBILE_MODULE_MAP} PROPERTIES MACOSX_PACKAGE_LOCATION Modules)
    set_target_properties(SolarMobile PROPERTIES
        FRAMEWORK TRUE
        FRAMEWORK_VERSION A
        OUTPUT_NAME SolarMobile
        MACOSX_FRAMEWORK_IDENTIFIER com.solarproxy.SolarMobile
        MACOSX_FRAMEWORK_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_FRAMEWORK_BUNDLE_VERSION ${PROJECT_VERSION}
        PUBLIC_HEADER "${SOLAR_MOBILE_PUBLIC_HEADERS}"
        INSTALL_NAME_DIR "@rpath"
        BUILD_WITH_INSTALL_RPATH TRUE
    )
    target_include_directories(SolarMobile PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ios/include")
    target_compile_options(SolarMobile PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(SolarMobile PRIVATE "-framework Foundation" "-framework Security")
else()
    add_library(SolarMobile SHARED ${SOLAR_MOBILE_SOURCES})
    set_target_properties(SolarMobile PROPERTIES OUTPUT_NAME solarmobile)
endif()

target_include_directories(SolarMobile PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(SolarMobile PRIVATE Solar::Core Solar::Features)
solar_enable_warnings(SolarMobile)

if(WIN32)
    target_compile_definitions(SolarMobile PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

option(SOLAR_BUILD_MOBILE_STATIC "Build the static desktop engine and its single-archive bundle" OFF)
if(SOLAR_BUILD_MOBILE_STATIC)
    add_library(SolarMobileStatic STATIC ${SOLAR_MOBILE_SOURCES})
    target_include_directories(SolarMobileStatic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(SolarMobileStatic PRIVATE Solar::Core Solar::Features)
    solar_enable_warnings(SolarMobileStatic)
    if(WIN32)
        target_compile_definitions(SolarMobileStatic PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()

    include(BundleStaticLibraries)
    solar_bundle_static_libraries(SolarMobileStatic solarengine)

    if(WIN32 AND NOT SOLAR_STATIC_OPENSSL)
        set(solar_static_targets SolarMobileStatic SolarCore SolarFeatures FalconNetwork FalconProtocol FalconShared
            datachannel-static usrsctp juice-static snappy plog)
        export(TARGETS ${solar_static_targets} NAMESPACE SolarEngine::
            FILE "${CMAKE_BINARY_DIR}/SolarMobileStaticTargets.cmake")
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SolarMobileStaticConfig.cmake.in"
            "${CMAKE_BINARY_DIR}/SolarMobileStaticConfig.cmake" @ONLY)
    endif()
endif()
