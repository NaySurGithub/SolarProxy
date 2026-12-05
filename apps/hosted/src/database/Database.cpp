#include "solar/hosted/database/Database.h"

#include <mysql.h>

#include <utility>

namespace solar::hosted {
namespace {

constexpr unsigned int kConnectTimeoutSeconds = 5;
constexpr unsigned int kReadTimeoutSeconds = 10;
constexpr unsigned int kWriteTimeoutSeconds = 10;
constexpr size_t kMaximumIdleConnections = 10;
constexpr const char *kCharset = "utf8mb4";

std::once_flag libraryInitialized;

void initializeLibrary() {
    std::call_once(libraryInitialized, [] {
        mysql_library_init(0, nullptr, nullptr);
    });
}

}

DatabaseError::DatabaseError(unsigned int code, const std::string &message)
    : std::runtime_error(message), code_(code) {
}

unsigned int DatabaseError::code() const {
    return code_;
}

DatabaseConnection::DatabaseConnection(Database &database, st_mysql *handle) : database_(database), handle_(handle) {
}

DatabaseConnection::~DatabaseConnection() {
    database_.release(handle_, broken_);
}

void DatabaseConnection::fail() {
    const unsigned int code = mysql_errno(handle_);
    const std::string message = mysql_error(handle_);
    broken_ = true;
    throw DatabaseError(code, message);
}

std::string DatabaseConnection::quote(const std::string &value) {
    std::string escaped(value.size() * 2 + 1, '\0');
    const auto length = mysql_real_escape_string(handle_, escaped.data(), value.data(),
                                                 static_cast<unsigned long>(value.size()));
    escaped.resize(length);
    return "'" + escaped + "'";
}

std::string DatabaseConnection::quote(int64_t value) {
    return std::to_string(value);
}

uint64_t DatabaseConnection::execute(const std::string &sql) {
    if (mysql_real_query(handle_, sql.data(), static_cast<unsigned long>(sql.size())) != 0) {
        fail();
    }
    if (MYSQL_RES *result = mysql_store_result(handle_)) {
        mysql_free_result(result);
    }
    return mysql_affected_rows(handle_);
}

std::vector<Row> DatabaseConnection::query(const std::string &sql) {
    if (mysql_real_query(handle_, sql.data(), static_cast<unsigned long>(sql.size())) != 0) {
        fail();
    }
    MYSQL_RES *result = mysql_store_result(handle_);
    if (result == nullptr) {
        if (mysql_field_count(handle_) != 0) {
            fail();
        }
        return {};
    }
    std::vector<Row> rows;
    const auto columns = mysql_num_fields(result);
    while (MYSQL_ROW values = mysql_fetch_row(result)) {
        const auto *lengths = mysql_fetch_lengths(result);
        Row row;
        row.reserve(columns);
        for (unsigned int column = 0; column < columns; ++column) {
            if (values[column] == nullptr) {
                row.emplace_back(std::nullopt);
            } else {
                row.emplace_back(std::string(values[column], lengths[column]));
            }
        }
        rows.push_back(std::move(row));
    }
    mysql_free_result(result);
    return rows;
}

Database::Database(DatabaseConfig config) : config_(std::move(config)) {
    initializeLibrary();
    release(open(), false);
}

Database::~Database() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto *handle : idle_) {
        mysql_close(handle);
    }
}

st_mysql *Database::open() {
    MYSQL *handle = mysql_init(nullptr);
    if (handle == nullptr) {
        throw DatabaseError(0, "Could not allocate a database connection");
    }
    mysql_options(handle, MYSQL_OPT_CONNECT_TIMEOUT, &kConnectTimeoutSeconds);
    mysql_options(handle, MYSQL_OPT_READ_TIMEOUT, &kReadTimeoutSeconds);
    mysql_options(handle, MYSQL_OPT_WRITE_TIMEOUT, &kWriteTimeoutSeconds);
    mysql_options(handle, MYSQL_SET_CHARSET_NAME, kCharset);
    const my_bool plain = 0;
    mysql_options(handle, MYSQL_OPT_SSL_ENFORCE, &plain);
    mysql_options(handle, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &plain);
    if (mysql_real_connect(handle, config_.host.c_str(), config_.username.c_str(), config_.password.c_str(),
                           config_.name.c_str(), config_.port, nullptr, 0) == nullptr) {
        const DatabaseError error(mysql_errno(handle), std::string("Could not connect to the database: ") +
                                                           mysql_error(handle));
        mysql_close(handle);
        throw error;
    }
    return handle;
}

std::unique_ptr<DatabaseConnection> Database::connect() {
    st_mysql *handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!idle_.empty()) {
            handle = idle_.back();
            idle_.pop_back();
        }
    }
    if (handle != nullptr && mysql_ping(handle) != 0) {
        mysql_close(handle);
        handle = nullptr;
    }
    if (handle == nullptr) {
        handle = open();
    }
    return std::make_unique<DatabaseConnection>(*this, handle);
}

void Database::release(st_mysql *handle, bool broken) {
    if (!broken) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idle_.size() < kMaximumIdleConnections) {
            idle_.push_back(handle);
            return;
        }
    }
    mysql_close(handle);
}

Transaction::Transaction(DatabaseConnection &connection) : connection_(connection) {
    connection_.execute("START TRANSACTION");
}

Transaction::~Transaction() {
    if (!finished_) {
        try {
            connection_.execute("ROLLBACK");
        } catch (const DatabaseError &) {
        }
    }
}

void Transaction::commit() {
    connection_.execute("COMMIT");
    finished_ = true;
}

}
