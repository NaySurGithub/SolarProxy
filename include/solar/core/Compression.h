#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace solar {

std::optional<std::string> inflateStream(const void *data, size_t size, size_t limit);
bool gzipCompressed(const std::string &data);
bool zlibCompressed(const std::string &data);

}
