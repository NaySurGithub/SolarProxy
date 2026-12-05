#pragma once

#include "solar/hosted/config/HostedConfig.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

struct st_mysql;

namespace solar::hosted {

class DatabaseError : public std::runtime_error {
public:
    DatabaseError(unsigned int code, const std::string &message);

    unsigned int code() const;

private:
    unsigned int code_;
};

using Row = std::vector<std::optional<std::string>>;

class Database;

class DatabaseConnection {
public:
    DatabaseConnection(Database &database, st_mysql *handle);
    ~DatabaseConnection();

    DatabaseConnection(const DatabaseConnection &) = delete;
    DatabaseConnection &operator=(const DatabaseConnection &) = delete;

    std::string quote(const std::string &value);
    std::string quote(int64_t value);
    uint64_t execute(const std::string &sql);
    std::vector<Row> query(const std::string &sql);

private:
    [[noreturn]] void fail();

    Database &database_;
    st_mysql *handle_;
    bool broken_ = false;
};

class Database {
public:
    explicit Database(DatabaseConfig config);
    ~Database();

    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    std::unique_ptr<DatabaseConnection> connect();

private:
    friend class DatabaseConnection;

    st_mysql *open();
    void release(st_mysql *handle, bool broken);

    DatabaseConfig config_;
    std::mutex mutex_;
    std::vector<st_mysql *> idle_;
};

class Transaction {
public:
    explicit Transaction(DatabaseConnection &connection);
    ~Transaction();

    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;

    void commit();

private:
    DatabaseConnection &connection_;
    bool finished_ = false;
};

}
