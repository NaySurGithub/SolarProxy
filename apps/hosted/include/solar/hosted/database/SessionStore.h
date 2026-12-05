#pragma once

#include "solar/hosted/database/Database.h"
#include "solar/hosted/security/Crypto.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace solar::hosted {

struct Reservation {
    std::string id;
    std::string userId;
    std::string minecraftAccountId;
    std::string xuid;
    std::string gamertag;
    std::string targetTitle;
    std::string targetAddress;
    std::string deviceProfile;
    std::string encryptedRefreshToken;
    int64_t expiresAt = 0;
};

struct AdminCommand {
    std::string id;
    std::string type;
    std::string targetXuid;
    std::string message;
    int countdownSeconds = 0;
};

class SessionStore {
public:
    SessionStore(Database &database, const std::string &sessionSecret);

    std::optional<Reservation> acquire(const std::string &ip, const std::string &xuid);
    void consume(const std::string &id);
    void rearmTransfer(const std::string &id, const std::string &targetAddress, int64_t expiresAt);
    void release(const std::string &id);
    std::string refreshToken(const Reservation &reservation) const;
    void saveRefreshToken(const std::string &accountId, const std::string &refreshToken);
    void setPresence(const Reservation &reservation, bool online);
    std::vector<AdminCommand> pendingAdminCommands();
    void completeAdminCommand(const std::string &id);

private:
    void prepareSchema();

    Database &database_;
    crypto::TokenCipher cipher_;
};

}
