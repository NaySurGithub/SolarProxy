#include "solar/mobile/api/CallbackCredentialStore.h"

#include <cstdlib>
#include <stdexcept>

namespace solar::mobile {

CallbackCredentialStore::CallbackCredentialStore(solar_credential_store callbacks) : callbacks_(callbacks) {
}

CallbackCredentialStore::~CallbackCredentialStore() {
    if (callbacks_.release != nullptr) {
        callbacks_.release(callbacks_.context);
    }
}

std::optional<std::string> CallbackCredentialStore::load(const std::string &key) {
    uint8_t *data = nullptr;
    size_t size = 0;
    if (callbacks_.load(callbacks_.context, key.c_str(), &data, &size) != 0) {
        throw std::runtime_error("Credential store could not load " + key);
    }
    if (data == nullptr) {
        return std::nullopt;
    }
    std::string value(reinterpret_cast<const char *>(data), size);
    std::free(data);
    return value;
}

void CallbackCredentialStore::store(const std::string &key, const std::string &data) {
    if (callbacks_.store(callbacks_.context, key.c_str(), reinterpret_cast<const uint8_t *>(data.data()),
                         data.size()) != 0) {
        throw std::runtime_error("Credential store could not save " + key);
    }
}

void CallbackCredentialStore::remove(const std::string &key) {
    if (callbacks_.remove(callbacks_.context, key.c_str()) != 0) {
        throw std::runtime_error("Credential store could not delete " + key);
    }
}

}
