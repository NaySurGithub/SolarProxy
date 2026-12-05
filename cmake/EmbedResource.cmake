function(solar_embed_resource target symbol path)
    file(READ "${path}" content HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${content}")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
    file(WRITE "${output}"
        "#include <cstddef>\n"
        "namespace solar::resources {\n"
        "extern const unsigned char ${symbol}[] = {${bytes}};\n"
        "extern const std::size_t ${symbol}Size = sizeof(${symbol});\n"
        "}\n")
    target_sources(${target} PRIVATE "${output}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
endfunction()
