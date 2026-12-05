#include "solar/mobile/engine/CredentialStore.h"

#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace solar::mobile {
namespace {

std::mutex fileMutex;

}

void writeFileAtomically(const std::filesystem::path &path, const std::string &data) {
    std::filesystem::create_directories(path.parent_path());
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << data;
        if (!file) {
            throw std::runtime_error("Could not write " + temporary.string());
        }
    }
    std::error_code ignored;
    std::filesystem::permissions(temporary, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 ignored);
    std::filesystem::rename(temporary, path);
}

FileCredentialStore::FileCredentialStore(std::filesystem::path directory) : directory_(std::move(directory)) {
}

std::filesystem::path FileCredentialStore::pathFor(const std::string &key) const {
    return directory_ / (key + ".json");
}

std::optional<std::string> FileCredentialStore::load(const std::string &key) {
    std::lock_guard<std::mutex> lock(fileMutex);
    std::ifstream file(pathFor(key), std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

void FileCredentialStore::store(const std::string &key, const std::string &data) {
    std::lock_guard<std::mutex> lock(fileMutex);
    writeFileAtomically(pathFor(key), data);
}

void FileCredentialStore::remove(const std::string &key) {
    std::lock_guard<std::mutex> lock(fileMutex);
    std::error_code ignored;
    std::filesystem::remove(pathFor(key), ignored);
}

}
