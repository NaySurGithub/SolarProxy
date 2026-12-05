#include "solar/hosted/database/SessionStore.h"

#include <chrono>
#include <cstdlib>
#include <stdexcept>

namespace solar::hosted {
namespace {

constexpr unsigned int kDuplicateColumnError = 1060;
constexpr int kMaximumAdminCommands = 50;

int64_t nowMilliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string text(const Row &row, size_t column) {
    return column < row.size() && row[column] ? *row[column] : std::string();
}

int64_t number(const Row &row, size_t column) {
    return std::strtoll(text(row, column).c_str(), nullptr, 10);
}

const char *const kControlTables[] = {
    "CREATE TABLE IF NOT EXISTS proxy_presence ("
    "session_id VARCHAR(64) PRIMARY KEY, user_id VARCHAR(64) NOT NULL, xuid VARCHAR(64) NOT NULL, "
    "gamertag VARCHAR(255) NOT NULL, target_title VARCHAR(128) NOT NULL, target_address VARCHAR(255) NOT NULL, "
    "status VARCHAR(16) NOT NULL, connected_at BIGINT NOT NULL, updated_at BIGINT NOT NULL)",
    "CREATE TABLE IF NOT EXISTS proxy_admin_commands ("
    "id VARCHAR(64) PRIMARY KEY, command_type VARCHAR(32) NOT NULL, target_xuid VARCHAR(64) NULL, "
    "message TEXT NULL, countdown_seconds INT NULL, created_by VARCHAR(64) NOT NULL, "
    "status VARCHAR(16) NOT NULL, created_at BIGINT NOT NULL, processed_at BIGINT NULL)",
    "CREATE TABLE IF NOT EXISTS proxy_profiler ("
    "id VARCHAR(16) PRIMARY KEY, watch_until BIGINT NOT NULL DEFAULT 0, "
    "payload MEDIUMTEXT NULL, updated_at BIGINT NOT NULL)",
};

}

SessionStore::SessionStore(Database &database, const std::string &sessionSecret)
    : database_(database), cipher_(sessionSecret) {
    prepareSchema();
}

void SessionStore::prepareSchema() {
    auto connection = database_.connect();
    try {
        connection->execute("ALTER TABLE proxy_sessions ADD COLUMN gateway_xuid VARCHAR(64) NULL");
    } catch (const DatabaseError &error) {
        if (error.code() != kDuplicateColumnError) {
            throw;
        }
        connection = database_.connect();
    }
    for (const auto *statement : kControlTables) {
        connection->execute(statement);
    }
    connection->execute("UPDATE proxy_admin_commands SET status = 'pending' WHERE status = 'processing'");
}

std::optional<Reservation> SessionStore::acquire(const std::string &ip, const std::string &xuid) {
    const auto now = nowMilliseconds();
    auto connection = database_.connect();
    auto &db = *connection;
    Transaction transaction(db);
    db.execute("UPDATE proxy_sessions SET status = 'expired', updated_at = " + db.quote(now) +
               " WHERE status IN ('pending', 'claimed', 'connecting') AND expires_at <= " + db.quote(now));
    const auto rows = db.query(
        "SELECT ps.id, ps.user_id, ps.minecraft_account_id, ps.xuid, ps.gamertag, ps.target_title, "
        "ps.target_address, ps.expires_at, ma.refresh_token_encrypted, COALESCE(up.device_profile, 'normal') "
        "FROM proxy_sessions ps "
        "JOIN minecraft_accounts ma ON ma.id = ps.minecraft_account_id AND ma.user_id = ps.user_id "
        "LEFT JOIN user_preferences up ON up.user_id = ps.user_id "
        "WHERE ps.gateway_xuid = " + db.quote(xuid) + " AND ps.source_ip = " + db.quote(ip) +
        " AND ps.status = 'claimed' AND ps.expires_at > " + db.quote(now) +
        " ORDER BY ps.created_at DESC LIMIT 1 FOR UPDATE");
    if (rows.empty()) {
        return std::nullopt;
    }
    const auto &row = rows.front();
    Reservation reservation;
    reservation.id = text(row, 0);
    reservation.userId = text(row, 1);
    reservation.minecraftAccountId = text(row, 2);
    reservation.xuid = text(row, 3);
    reservation.gamertag = text(row, 4);
    reservation.targetTitle = text(row, 5);
    reservation.targetAddress = text(row, 6);
    reservation.expiresAt = number(row, 7);
    reservation.encryptedRefreshToken = text(row, 8);
    reservation.deviceProfile = text(row, 9);
    const auto updated =
        db.execute("UPDATE proxy_sessions SET status = 'connecting', updated_at = " + db.quote(now) +
                   " WHERE id = " + db.quote(reservation.id) + " AND status = 'claimed' AND expires_at > " +
                   db.quote(now));
    if (updated != 1) {
        return std::nullopt;
    }
    transaction.commit();
    return reservation;
}

void SessionStore::consume(const std::string &id) {
    const auto now = nowMilliseconds();
    auto connection = database_.connect();
    auto &db = *connection;
    const auto updated = db.execute("UPDATE proxy_sessions SET status = 'consumed', consumed_at = " + db.quote(now) +
                                    ", updated_at = " + db.quote(now) + " WHERE id = " + db.quote(id) +
                                    " AND status = 'connecting' AND expires_at > " + db.quote(now));
    if (updated != 1) {
        throw std::runtime_error("Connection session is no longer valid");
    }
}

void SessionStore::rearmTransfer(const std::string &id, const std::string &targetAddress, int64_t expiresAt) {
    const auto now = nowMilliseconds();
    if (targetAddress.empty()) {
        throw std::runtime_error("Transfer target address is empty");
    }
    if (expiresAt <= now) {
        throw std::runtime_error("Connection session has expired");
    }
    auto connection = database_.connect();
    auto &db = *connection;
    const auto updated = db.execute(
        "UPDATE proxy_sessions SET status = 'claimed', target_address = " + db.quote(targetAddress) +
        ", consumed_at = NULL, expires_at = " + db.quote(expiresAt) + ", updated_at = " + db.quote(now) +
        " WHERE id = " + db.quote(id) + " AND status IN ('connecting', 'consumed') AND expires_at > " + db.quote(now));
    if (updated != 1) {
        throw std::runtime_error("Connection session is no longer transferable");
    }
}

void SessionStore::release(const std::string &id) {
    const auto now = nowMilliseconds();
    auto connection = database_.connect();
    auto &db = *connection;
    db.execute("UPDATE proxy_sessions SET status = IF(expires_at > " + db.quote(now) +
               ", 'claimed', 'expired'), updated_at = " + db.quote(now) + " WHERE id = " + db.quote(id) +
               " AND status = 'connecting'");
}

std::string SessionStore::refreshToken(const Reservation &reservation) const {
    return cipher_.decrypt(reservation.encryptedRefreshToken);
}

void SessionStore::saveRefreshToken(const std::string &accountId, const std::string &refreshToken) {
    const auto encrypted = cipher_.encrypt(refreshToken);
    auto connection = database_.connect();
    auto &db = *connection;
    db.execute("UPDATE minecraft_accounts SET refresh_token_encrypted = " + db.quote(encrypted) +
               ", updated_at = " + db.quote(nowMilliseconds()) + " WHERE id = " + db.quote(accountId));
}

void SessionStore::setPresence(const Reservation &reservation, bool online) {
    const auto now = nowMilliseconds();
    auto connection = database_.connect();
    auto &db = *connection;
    db.execute("INSERT INTO proxy_presence (session_id, user_id, xuid, gamertag, target_title, target_address, "
               "status, connected_at, updated_at) VALUES (" +
               db.quote(reservation.id) + ", " + db.quote(reservation.userId) + ", " + db.quote(reservation.xuid) +
               ", " + db.quote(reservation.gamertag) + ", " + db.quote(reservation.targetTitle) + ", " +
               db.quote(reservation.targetAddress) + ", " + db.quote(std::string(online ? "online" : "offline")) +
               ", " + db.quote(now) + ", " + db.quote(now) +
               ") ON DUPLICATE KEY UPDATE target_title = VALUES(target_title), "
               "target_address = VALUES(target_address), status = VALUES(status), updated_at = VALUES(updated_at)");
}

std::vector<AdminCommand> SessionStore::pendingAdminCommands() {
    auto connection = database_.connect();
    auto &db = *connection;
    Transaction transaction(db);
    const auto rows = db.query("SELECT id, command_type, COALESCE(target_xuid, ''), COALESCE(message, ''), "
                               "COALESCE(countdown_seconds, 0) FROM proxy_admin_commands WHERE status = 'pending' "
                               "ORDER BY created_at LIMIT " +
                               std::to_string(kMaximumAdminCommands) + " FOR UPDATE");
    std::vector<AdminCommand> commands;
    commands.reserve(rows.size());
    for (const auto &row : rows) {
        AdminCommand command;
        command.id = text(row, 0);
        command.type = text(row, 1);
        command.targetXuid = text(row, 2);
        command.message = text(row, 3);
        command.countdownSeconds = static_cast<int>(number(row, 4));
        db.execute("UPDATE proxy_admin_commands SET status = 'processing' WHERE id = " + db.quote(command.id) +
                   " AND status = 'pending'");
        commands.push_back(std::move(command));
    }
    transaction.commit();
    return commands;
}

void SessionStore::completeAdminCommand(const std::string &id) {
    auto connection = database_.connect();
    auto &db = *connection;
    db.execute("UPDATE proxy_admin_commands SET status = 'completed', processed_at = " + db.quote(nowMilliseconds()) +
               " WHERE id = " + db.quote(id) + " AND status = 'processing'");
}

}
