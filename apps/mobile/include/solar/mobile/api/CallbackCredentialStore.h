#pragma once

#include "solar/mobile/api/solar_mobile.h"
#include "solar/mobile/engine/CredentialStore.h"

namespace solar::mobile {

class CallbackCredentialStore final : public CredentialStore {
public:
    explicit CallbackCredentialStore(solar_credential_store callbacks);
    ~CallbackCredentialStore() override;

    CallbackCredentialStore(const CallbackCredentialStore &) = delete;
    CallbackCredentialStore &operator=(const CallbackCredentialStore &) = delete;

    std::optional<std::string> load(const std::string &key) override;
    void store(const std::string &key, const std::string &data) override;
    void remove(const std::string &key) override;

private:
    solar_credential_store callbacks_;
};

}
