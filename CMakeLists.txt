cmake_minimum_required(VERSION 3.25)
project(SolarProxy VERSION 0.1.40 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(SOLAR_BUILD_DESKTOP "Build the desktop application" ON)
option(SOLAR_BUILD_HOSTED "Build the hosted multi-user application" ON)
option(SOLAR_BUILD_MOBILE "Build the mobile engine library" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Dependencies)
include(CompilerWarnings)
include(EmbedResource)

add_subdirectory(src)

if(SOLAR_BUILD_DESKTOP)
    add_subdirectory(apps/desktop)
endif()

option(SOLAR_BUILD_PATHFINDING_TESTS "Build Pathfind regression tests" OFF)
if(SOLAR_BUILD_PATHFINDING_TESTS)
    enable_testing()
    add_executable(SolarPathfindRequestTest tests/pathfinding/Request.cpp src/game/pathfinding/PathfindRequest.cpp)
    target_include_directories(SolarPathfindRequestTest PRIVATE include)
    add_test(NAME pathfind-request COMMAND SolarPathfindRequestTest)
    add_executable(SolarPathfindControllerTest tests/pathfinding/Controller.cpp)
    target_link_libraries(SolarPathfindControllerTest PRIVATE SolarCore)
    add_test(NAME pathfind-controller COMMAND SolarPathfindControllerTest)
    add_executable(SolarPathfindNavigationTest tests/pathfinding/Navigation.cpp)
    target_link_libraries(SolarPathfindNavigationTest PRIVATE SolarCore)
    add_test(NAME pathfind-navigation COMMAND SolarPathfindNavigationTest)
    add_executable(SolarPathfindModuleTest
        tests/pathfinding/Module.cpp
        src/features/modules/movement/Pathfind.cpp)
    target_link_libraries(SolarPathfindModuleTest PRIVATE SolarCore)
    add_test(NAME pathfind-module COMMAND SolarPathfindModuleTest)
endif()

if(SOLAR_BUILD_HOSTED)
    include(MariaDB)
    add_subdirectory(apps/hosted)
endif()

if(SOLAR_BUILD_MOBILE)
    add_subdirectory(apps/mobile)
endif()

option(SOLAR_BUILD_AUTH_TESTS "Build mobile authentication regression tests" OFF)
option(SOLAR_BUILD_VISUAL_TESTS "Build visual module regression tests" OFF)
option(SOLAR_BUILD_AUTO_SOUP_TESTS "Build AutoSoup item selection regression tests" OFF)
if(SOLAR_BUILD_AUTO_SOUP_TESTS)
    enable_testing()
    add_executable(SolarAutoSoupTest
        tests/combat/AutoSoup.cpp
        src/features/modules/combat/AutoSoup.cpp
        apps/mobile/src/engine/ModuleStore.cpp)
    target_include_directories(SolarAutoSoupTest PRIVATE apps/mobile/include)
    target_link_libraries(SolarAutoSoupTest PRIVATE SolarCore)
    add_test(NAME auto-soup-item-selection COMMAND SolarAutoSoupTest)
endif()

if(SOLAR_BUILD_VISUAL_TESTS)
    enable_testing()
    add_executable(SolarPlayerEspTest
        tests/visual/PlayerEsp.cpp
        src/features/modules/visual/PlayerEsp.cpp
        src/features/modules/combat/HitBox.cpp)
    target_link_libraries(SolarPlayerEspTest PRIVATE SolarCore)
    add_test(NAME player-esp-hitbox COMMAND SolarPlayerEspTest)
endif()

option(SOLAR_BUILD_SKIN_TESTS "Build skin login and appearance regression tests" OFF)
if(SOLAR_BUILD_SKIN_TESTS)
    enable_testing()
    add_executable(SolarSkinTest tests/login/Skin.cpp)
    target_link_libraries(SolarSkinTest PRIVATE SolarCore)
    add_test(NAME skin-appearance COMMAND SolarSkinTest)
endif()

if(SOLAR_BUILD_AUTH_TESTS)
    enable_testing()
    add_executable(SolarLiveAuthenticationTest tests/mobile/LiveAuthentication.cpp)
    target_link_libraries(SolarLiveAuthenticationTest PRIVATE FalconNetwork)
    add_test(NAME mobile-live-authentication COMMAND SolarLiveAuthenticationTest)
    add_executable(SolarAccountRegistryTest tests/mobile/AccountRegistry.cpp apps/mobile/src/engine/AccountRegistry.cpp)
    target_include_directories(SolarAccountRegistryTest PRIVATE apps/mobile/include)
    target_link_libraries(SolarAccountRegistryTest PRIVATE SolarCore)
    add_test(NAME mobile-account-registry COMMAND SolarAccountRegistryTest)
    if(UNIX)
        add_executable(SolarHttpCancellationTest tests/mobile/HttpCancellation.cpp)
        target_link_libraries(SolarHttpCancellationTest PRIVATE FalconNetwork)
        add_test(NAME mobile-http-cancellation COMMAND SolarHttpCancellationTest)
    endif()
endif()

option(SOLAR_BUILD_DESKTOP_TESTS "Build desktop connection-menu regression tests" OFF)
if(SOLAR_BUILD_DESKTOP_TESTS)
    enable_testing()
    add_executable(SolarDesktopConnectionMenuTest
        tests/desktop/ConnectionMenu.cpp
        apps/desktop/src/servers/ServerMenu.cpp
        apps/desktop/src/servers/ServerHistory.cpp
        apps/desktop/src/cli/Console.cpp
        apps/desktop/src/platform/Paths.cpp)
    target_include_directories(SolarDesktopConnectionMenuTest PRIVATE apps/desktop/include)
    target_link_libraries(SolarDesktopConnectionMenuTest PRIVATE SolarCore)
    add_test(NAME desktop-connection-menu COMMAND SolarDesktopConnectionMenuTest)
endif()

option(SOLAR_BUILD_I18N_DUMP "Build the i18n string dump tool" OFF)
if(SOLAR_BUILD_I18N_DUMP)
    add_executable(SolarI18nDump tools/I18nDump.cpp)
    target_link_libraries(SolarI18nDump PRIVATE Solar::Core Solar::Features)
endif()

option(SOLAR_BUILD_LOGIN_DIAGNOSTIC_TESTS "Build login diagnostic privacy regression test" OFF)
if(SOLAR_BUILD_LOGIN_DIAGNOSTIC_TESTS)
    enable_testing()
    add_executable(SolarLoginDiagnosticTest tests/login/Diagnostic.cpp)
    target_link_libraries(SolarLoginDiagnosticTest PRIVATE SolarCore)
    add_test(NAME login-diagnostic-privacy COMMAND SolarLoginDiagnosticTest)
endif()

option(SOLAR_BUILD_BDS_FLY_TESTS "Build client-side BdsFly platform regression test" OFF)
if(SOLAR_BUILD_BDS_FLY_TESTS)
    enable_testing()
    add_executable(SolarBdsFlyTest tests/movement/BdsFly.cpp src/features/modules/movement/BdsFly.cpp)
    target_link_libraries(SolarBdsFlyTest PRIVATE SolarCore)
    add_test(NAME bds-fly-local-platform COMMAND SolarBdsFlyTest)
endif()

if(SOLAR_BUILD_BDS_FLY_TESTS)
    add_executable(SolarBdsNoFallTest tests/movement/BdsNoFall.cpp
        src/features/modules/movement/BdsFly.cpp src/features/modules/movement/BdsNoFall.cpp)
    target_link_libraries(SolarBdsNoFallTest PRIVATE SolarCore)
    add_test(NAME bds-no-fall-platform-pulses COMMAND SolarBdsNoFallTest)
endif()

if(SOLAR_BUILD_BDS_FLY_TESTS)
    add_executable(SolarBdsVelocityTest tests/movement/BdsVelocity.cpp
        src/features/modules/movement/BdsFly.cpp src/features/modules/movement/BdsVelocity.cpp)
    target_link_libraries(SolarBdsVelocityTest PRIVATE SolarCore)
    add_test(NAME bds-velocity-local-wall COMMAND SolarBdsVelocityTest)
endif()

option(SOLAR_BUILD_RAKNET_CONNECT_TESTS "Build RakNet connection deadline regression tests" OFF)
if(SOLAR_BUILD_RAKNET_CONNECT_TESTS)
    enable_testing()
    add_executable(SolarRakNetConnectTest tests/network/RakNetConnect.cpp)
    target_link_libraries(SolarRakNetConnectTest PRIVATE FalconNetwork)
    add_test(NAME raknet-delayed-connection COMMAND SolarRakNetConnectTest)
endif()

option(SOLAR_BUILD_WORLD_TRANSITION_TESTS "Build world transition regression tests" OFF)
if(SOLAR_BUILD_WORLD_TRANSITION_TESTS)
    enable_testing()
    add_executable(SolarRelogTerrainTest tests/network/RelogTerrain.cpp)
    target_link_libraries(SolarRelogTerrainTest PRIVATE SolarCore)
    add_test(NAME relog-terrain COMMAND SolarRelogTerrainTest)
    add_executable(SolarRelogPacksTest tests/network/RelogPacks.cpp)
    target_link_libraries(SolarRelogPacksTest PRIVATE SolarCore)
    add_test(NAME relog-packs COMMAND SolarRelogPacksTest)
    add_executable(SolarNetherNetEndpointTest tests/network/NetherNetEndpoint.cpp)
    target_link_libraries(SolarNetherNetEndpointTest PRIVATE SolarCore)
    add_test(NAME nethernet-endpoint COMMAND SolarNetherNetEndpointTest)
    add_executable(SolarWorldTransferTest tests/network/WorldTransfer.cpp)
    target_link_libraries(SolarWorldTransferTest PRIVATE SolarCore)
    add_test(NAME nethernet-listener COMMAND SolarWorldTransferTest listener)
    add_test(NAME world-transfer COMMAND SolarWorldTransferTest)
    add_test(NAME world-transfer-rejected COMMAND SolarWorldTransferTest rejected)
    add_test(NAME world-transfer-redirect COMMAND SolarWorldTransferTest redirect)
    add_test(NAME world-transfer-required-pack COMMAND SolarWorldTransferTest required-pack)
    add_test(NAME world-transfer-changed-stack COMMAND SolarWorldTransferTest changed-stack)
    set_tests_properties(nethernet-listener world-transfer world-transfer-rejected world-transfer-redirect world-transfer-required-pack
        world-transfer-changed-stack
        PROPERTIES TIMEOUT 40)
endif()
