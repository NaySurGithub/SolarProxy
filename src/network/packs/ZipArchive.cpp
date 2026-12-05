#include "solar/network/packs/ZipArchive.h"

#include <zlib.h>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace solar {
namespace {

constexpr uint32_t kLocalHeaderSignature = 0x04034b50;
constexpr uint32_t kCentralHeaderSignature = 0x02014b50;
constexpr uint32_t kEndOfDirectorySignature = 0x06054b50;
constexpr size_t kLocalHeaderSize = 30;
constexpr size_t kCentralHeaderSize = 46;
constexpr size_t kEndOfDirectorySize = 22;
constexpr size_t kMaximumCommentSize = 0xffff;
constexpr uint16_t kMethodStored = 0;
constexpr uint16_t kMethodDeflated = 8;
constexpr uint16_t kVersion = 20;
constexpr uint16_t kUtf8Flag = 0x0800;
constexpr int kRawDeflateWindow = -MAX_WBITS;
constexpr size_t kMaximumEntrySize = 256u * 1024u * 1024u;

uint16_t read16(const std::string &data, size_t offset) {
    if (offset + 2 > data.size()) {
        throw std::runtime_error("Truncated zip archive");
    }
    return static_cast<uint16_t>(static_cast<unsigned char>(data[offset]) |
                                 static_cast<unsigned char>(data[offset + 1]) << 8);
}

uint32_t read32(const std::string &data, size_t offset) {
    return static_cast<uint32_t>(read16(data, offset)) | static_cast<uint32_t>(read16(data, offset + 2)) << 16;
}

void write16(std::string &output, uint16_t value) {
    output.push_back(static_cast<char>(value & 0xff));
    output.push_back(static_cast<char>(value >> 8));
}

void write32(std::string &output, uint32_t value) {
    write16(output, static_cast<uint16_t>(value & 0xffff));
    write16(output, static_cast<uint16_t>(value >> 16));
}

size_t findEndOfDirectory(const std::string &archive) {
    if (archive.size() < kEndOfDirectorySize) {
        throw std::runtime_error("Archive is too small to be a zip file");
    }
    const size_t lowest =
        archive.size() > kEndOfDirectorySize + kMaximumCommentSize ? archive.size() - kEndOfDirectorySize - kMaximumCommentSize : 0;
    for (size_t offset = archive.size() - kEndOfDirectorySize + 1; offset-- > lowest;) {
        if (read32(archive, offset) == kEndOfDirectorySignature) {
            return offset;
        }
    }
    throw std::runtime_error("Zip end of central directory not found");
}

std::string inflateRaw(const std::string &compressed, size_t expectedSize) {
    std::string output(expectedSize, '\0');
    z_stream stream{};
    if (inflateInit2(&stream, kRawDeflateWindow) != Z_OK) {
        throw std::runtime_error("Could not initialize zip decompression");
    }
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.data()));
    stream.avail_in = static_cast<uInt>(compressed.size());
    stream.next_out = reinterpret_cast<Bytef *>(output.data());
    stream.avail_out = static_cast<uInt>(output.size());
    const int result = inflate(&stream, Z_FINISH);
    const auto produced = stream.total_out;
    inflateEnd(&stream);
    if (result != Z_STREAM_END || produced != expectedSize) {
        throw std::runtime_error("Corrupted zip entry");
    }
    return output;
}

std::string deflateRaw(const std::string &data) {
    z_stream stream{};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, kRawDeflateWindow, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("Could not initialize zip compression");
    }
    std::string output(deflateBound(&stream, static_cast<uLong>(data.size())), '\0');
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef *>(output.data());
    stream.avail_out = static_cast<uInt>(output.size());
    const int result = deflate(&stream, Z_FINISH);
    output.resize(stream.total_out);
    deflateEnd(&stream);
    if (result != Z_STREAM_END) {
        throw std::runtime_error("Could not compress zip entry");
    }
    return output;
}

}

bool ZipEntry::isDirectory() const {
    return !name.empty() && name.back() == '/';
}

ZipReader::ZipReader(const std::string &archive) : archive_(archive) {
    const auto end = findEndOfDirectory(archive_);
    const auto count = read16(archive_, end + 10);
    size_t offset = read32(archive_, end + 16);
    entries_.reserve(count);
    for (uint16_t index = 0; index < count; ++index) {
        if (read32(archive_, offset) != kCentralHeaderSignature) {
            throw std::runtime_error("Invalid zip central directory");
        }
        ZipEntry entry;
        entry.method = read16(archive_, offset + 10);
        entry.crc32 = read32(archive_, offset + 16);
        entry.compressedSize = read32(archive_, offset + 20);
        entry.uncompressedSize = read32(archive_, offset + 24);
        const auto nameLength = read16(archive_, offset + 28);
        const auto extraLength = read16(archive_, offset + 30);
        const auto commentLength = read16(archive_, offset + 32);
        entry.localHeaderOffset = read32(archive_, offset + 42);
        if (offset + kCentralHeaderSize + nameLength > archive_.size()) {
            throw std::runtime_error("Truncated zip central directory");
        }
        entry.name = archive_.substr(offset + kCentralHeaderSize, nameLength);
        std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
        entries_.push_back(std::move(entry));
        offset += kCentralHeaderSize + nameLength + extraLength + commentLength;
    }
}

const std::vector<ZipEntry> &ZipReader::entries() const {
    return entries_;
}

const ZipEntry *ZipReader::find(const std::string &name) const {
    for (const auto &entry : entries_) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

std::string ZipReader::read(const ZipEntry &entry) const {
    if (entry.uncompressedSize > kMaximumEntrySize) {
        throw std::runtime_error("Zip entry is too large: " + entry.name);
    }
    const size_t header = entry.localHeaderOffset;
    if (read32(archive_, header) != kLocalHeaderSignature) {
        throw std::runtime_error("Invalid zip local header: " + entry.name);
    }
    const size_t start = header + kLocalHeaderSize + read16(archive_, header + 26) + read16(archive_, header + 28);
    if (start + entry.compressedSize > archive_.size()) {
        throw std::runtime_error("Truncated zip entry: " + entry.name);
    }
    const auto compressed = archive_.substr(start, entry.compressedSize);
    std::string data;
    if (entry.method == kMethodStored) {
        data = compressed;
    } else if (entry.method == kMethodDeflated) {
        data = inflateRaw(compressed, entry.uncompressedSize);
    } else {
        throw std::runtime_error("Unsupported zip compression method in " + entry.name);
    }
    const auto checksum =
        ::crc32(0L, reinterpret_cast<const Bytef *>(data.data()), static_cast<uInt>(data.size()));
    if (checksum != entry.crc32) {
        throw std::runtime_error("Zip entry checksum mismatch: " + entry.name);
    }
    return data;
}

void ZipWriter::add(const std::string &name, const std::string &data) {
    if (entryCount_ == std::numeric_limits<uint16_t>::max() ||
        output_.size() > std::numeric_limits<uint32_t>::max() - data.size()) {
        throw std::runtime_error("Zip archive is too large");
    }
    const auto checksum =
        static_cast<uint32_t>(::crc32(0L, reinterpret_cast<const Bytef *>(data.data()), static_cast<uInt>(data.size())));
    const auto compressed = deflateRaw(data);
    const bool store = compressed.size() >= data.size();
    const auto &payload = store ? data : compressed;
    const uint16_t method = store ? kMethodStored : kMethodDeflated;
    const auto offset = static_cast<uint32_t>(output_.size());

    write32(output_, kLocalHeaderSignature);
    write16(output_, kVersion);
    write16(output_, kUtf8Flag);
    write16(output_, method);
    write32(output_, 0);
    write32(output_, checksum);
    write32(output_, static_cast<uint32_t>(payload.size()));
    write32(output_, static_cast<uint32_t>(data.size()));
    write16(output_, static_cast<uint16_t>(name.size()));
    write16(output_, 0);
    output_ += name;
    output_ += payload;

    write32(centralDirectory_, kCentralHeaderSignature);
    write16(centralDirectory_, kVersion);
    write16(centralDirectory_, kVersion);
    write16(centralDirectory_, kUtf8Flag);
    write16(centralDirectory_, method);
    write32(centralDirectory_, 0);
    write32(centralDirectory_, checksum);
    write32(centralDirectory_, static_cast<uint32_t>(payload.size()));
    write32(centralDirectory_, static_cast<uint32_t>(data.size()));
    write16(centralDirectory_, static_cast<uint16_t>(name.size()));
    write16(centralDirectory_, 0);
    write16(centralDirectory_, 0);
    write16(centralDirectory_, 0);
    write16(centralDirectory_, 0);
    write32(centralDirectory_, 0);
    write32(centralDirectory_, offset);
    centralDirectory_ += name;
    ++entryCount_;
}

std::string ZipWriter::finish() {
    const auto directoryOffset = static_cast<uint32_t>(output_.size());
    output_ += centralDirectory_;
    write32(output_, kEndOfDirectorySignature);
    write16(output_, 0);
    write16(output_, 0);
    write16(output_, entryCount_);
    write16(output_, entryCount_);
    write32(output_, static_cast<uint32_t>(centralDirectory_.size()));
    write32(output_, directoryOffset);
    write16(output_, 0);
    centralDirectory_.clear();
    return std::move(output_);
}

}
