#pragma once

#include <sqlite3.h>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include "json.hpp"

using Json = nlohmann::json;

// Each statement owns its SQLite handle; all exits finalize it automatically.
class Statement {
    sqlite3_stmt* handle_ = nullptr;
public:
    Statement(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &handle_, nullptr) != SQLITE_OK) {
            sqlite3_finalize(handle_);
            throw std::runtime_error(sqlite3_errmsg(db));
        }
    }
    ~Statement() { sqlite3_finalize(handle_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    sqlite3_stmt* get() const { return handle_; }
    void bind(int position, const std::string& value) {
        if (sqlite3_bind_text(handle_, position, value.data(),
                              static_cast<int>(value.size()), SQLITE_TRANSIENT) != SQLITE_OK)
            throw std::runtime_error("Cannot bind text");
    }
    void bind(int position, std::int64_t value) {
        if (sqlite3_bind_int64(handle_, position, value) != SQLITE_OK)
            throw std::runtime_error("Cannot bind integer");
    }
    bool next() {
        const int result = sqlite3_step(handle_);
        if (result == SQLITE_ROW) return true;
        if (result == SQLITE_DONE) return false;
        throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(handle_)));
    }
};

class Database {
    sqlite3* db_ = nullptr;
    std::mutex mutex_;

    void execute(const char* sql) {
        if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db_));
    }
    static Json row(sqlite3_stmt* stmt) {
        auto text = [stmt](int column) {
            return std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, column)),
                               sqlite3_column_bytes(stmt, column));
        };
        return {{"id", sqlite3_column_int64(stmt, 0)}, {"title", text(1)},
                {"description", text(2)}, {"completed", sqlite3_column_int(stmt, 3) != 0},
                {"created_at", text(4)}};
    }
    std::optional<Json> find_unlocked(std::int64_t id) {
        Statement stmt(db_, "SELECT id,title,description,completed,created_at FROM tasks WHERE id=?");
        stmt.bind(1, id);
        if (stmt.next()) return row(stmt.get());
        return std::nullopt;
    }
public:
    explicit Database(const std::string& path) {
        try {
            if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                                SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK)
                throw std::runtime_error(db_ ? sqlite3_errmsg(db_) : "Cannot open database");
            sqlite3_busy_timeout(db_, 5000);
            execute("PRAGMA journal_mode=WAL;");
            execute("CREATE TABLE IF NOT EXISTS tasks ("
                    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "title TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',"
                    "completed INTEGER NOT NULL DEFAULT 0 CHECK(completed IN (0,1)),"
                    "created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ','now')));");
        } catch (...) {
            sqlite3_close(db_);
            throw;
        }
    }
    ~Database() { sqlite3_close(db_); }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    Json create(const Json& input) {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement stmt(db_, "INSERT INTO tasks(title,description,completed) VALUES(?,?,?)");
        stmt.bind(1, input.at("title").get<std::string>());
        stmt.bind(2, input.value("description", std::string{}));
        stmt.bind(3, static_cast<std::int64_t>(input.value("completed", false)));
        stmt.next();
        return *find_unlocked(sqlite3_last_insert_rowid(db_));
    }
    std::optional<Json> find(std::int64_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        return find_unlocked(id);
    }
    Json list(std::optional<bool> completed, int limit, int offset) {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement stmt(db_, "SELECT id,title,description,completed,created_at FROM tasks "
                            "WHERE (?=-1 OR completed=?) ORDER BY id LIMIT ? OFFSET ?");
        const std::int64_t filter = completed ? static_cast<int>(*completed) : -1;
        stmt.bind(1, filter);
        stmt.bind(2, filter);
        stmt.bind(3, limit);
        stmt.bind(4, offset);
        Json tasks = Json::array();
        while (stmt.next()) tasks.push_back(row(stmt.get()));
        return {{"tasks", tasks}, {"limit", limit}, {"offset", offset}, {"count", tasks.size()}};
    }
    std::optional<Json> update(std::int64_t id, const Json& patch) {
        // Serialize the entire read/modify/write operation across HTTP workers.
        std::lock_guard<std::mutex> lock(mutex_);
        auto current = find_unlocked(id);
        if (!current) return std::nullopt;
        for (const auto& item : patch.items()) (*current)[item.key()] = item.value();
        Statement stmt(db_, "UPDATE tasks SET title=?,description=?,completed=? WHERE id=?");
        stmt.bind(1, current->at("title").get<std::string>());
        stmt.bind(2, current->at("description").get<std::string>());
        stmt.bind(3, static_cast<std::int64_t>(current->at("completed").get<bool>()));
        stmt.bind(4, id);
        stmt.next();
        return current;
    }
    bool remove(std::int64_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement stmt(db_, "DELETE FROM tasks WHERE id=?");
        stmt.bind(1, id);
        stmt.next();
        return sqlite3_changes(db_) > 0;
    }
};
