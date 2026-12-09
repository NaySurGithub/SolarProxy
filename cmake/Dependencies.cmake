include(FetchContent)

set(SOLAR_FALCON_REVISION bf1f7339fa7c578b024c35fd13bd0ed0f9cd2d76)
set(SOLAR_LIBDATACHANNEL_REVISION 443f6934d9007eb7076ab7825ba330f355fcbead)
set(SOLAR_SNAPPY_REVISION 6af9287fbdb913f0794d0148c6aa43b58e63c8e3)
set(SOLAR_FALCON_BEDROCK_DATA_REVISION 270592388feeafa332dd9b5ee17e0dc12cb9c71d)
set(FALCON_BEDROCK_DATA_PROTOCOL 2259)

option(SOLAR_STATIC_OPENSSL "Build OpenSSL from source as static libraries" OFF)
if(ANDROID OR IOS OR SOLAR_STATIC_OPENSSL)
    include(OpenSSL)
endif()

set(FALCON_PROTOCOL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FALCON_SHARED_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FALCON_NETWORK_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare(libdatachannel
    GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
    GIT_TAG ${SOLAR_LIBDATACHANNEL_REVISION}
)
FetchContent_Declare(snappy
    GIT_REPOSITORY https://github.com/google/snappy.git
    GIT_TAG ${SOLAR_SNAPPY_REVISION}
)
FetchContent_Declare(falcon
    GIT_REPOSITORY https://github.com/Falcon-MC/Falcon.git
    GIT_TAG ${SOLAR_FALCON_REVISION}
    SOURCE_SUBDIR Falcon.Network
)

FetchContent_Declare(falcon_bedrock_data
    GIT_REPOSITORY https://github.com/Falcon-MC/BedrockData.git
    GIT_TAG ${SOLAR_FALCON_BEDROCK_DATA_REVISION}
    SOURCE_SUBDIR cmake
)

FetchContent_MakeAvailable(falcon falcon_bedrock_data)
include("${falcon_bedrock_data_SOURCE_DIR}/cmake/FalconBedrockData.cmake")

set(SOLAR_DEPENDENCY_MANIFEST "{\"format\":3,\"dependencies\":[]}")
set(solar_dependency_index 0)
foreach(solar_dependency IN ITEMS FALCON FALCON_BEDROCK_DATA LIBDATACHANNEL SNAPPY)
    string(TOLOWER "${solar_dependency}" solar_dependency_name)
    string(REPLACE "_" "-" solar_dependency_name "${solar_dependency_name}")
    string(JSON SOLAR_DEPENDENCY_MANIFEST SET "${SOLAR_DEPENDENCY_MANIFEST}" dependencies ${solar_dependency_index}
        "{\"name\":\"${solar_dependency_name}\",\"commit\":\"${SOLAR_${solar_dependency}_REVISION}\"}")
    math(EXPR solar_dependency_index "${solar_dependency_index} + 1")
endforeach()
file(WRITE "${CMAKE_BINARY_DIR}/dependencies.json" "${SOLAR_DEPENDENCY_MANIFEST}\n")
