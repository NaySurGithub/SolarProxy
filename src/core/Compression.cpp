#include "solar/core/Compression.h"

#include <zlib.h>

namespace solar {
namespace {

constexpr int kDetectHeader = 32 + MAX_WBITS;
constexpr size_t kBufferSize = 65536;

}

std::optional<std::string> inflateStream(const void *data, size_t size, size_t limit) {
    z_stream stream{};
    if (inflateInit2(&stream, kDetectHeader) != Z_OK) {
        return std::nullopt;
    }
    stream.next_in = static_cast<Bytef *>(const_cast<void *>(data));
    stream.avail_in = static_cast<uInt>(size);
    std::string out;
    char buffer[kBufferSize];
    int status = Z_OK;
    while (status == Z_OK) {
        stream.next_out = reinterpret_cast<Bytef *>(buffer);
        stream.avail_out = sizeof(buffer);
        status = inflate(&stream, Z_NO_FLUSH);
        if (status != Z_OK && status != Z_STREAM_END) {
            inflateEnd(&stream);
            return std::nullopt;
        }
        out.append(buffer, sizeof(buffer) - stream.avail_out);
        if (out.size() > limit) {
            inflateEnd(&stream);
            return std::nullopt;
        }
    }
    inflateEnd(&stream);
    if (status != Z_STREAM_END) {
        return std::nullopt;
    }
    return out;
}

bool gzipCompressed(const std::string &data) {
    return data.size() >= 2 && static_cast<unsigned char>(data[0]) == 0x1f &&
           static_cast<unsigned char>(data[1]) == 0x8b;
}

bool zlibCompressed(const std::string &data) {
    if (data.size() < 2) {
        return false;
    }
    const auto first = static_cast<unsigned char>(data[0]);
    const auto second = static_cast<unsigned char>(data[1]);
    return (first & 0x0f) == 8 && ((static_cast<unsigned>(first) << 8) | second) % 31 == 0;
}

}
