#include "Database.h"

#include <filesystem>
#include <stdexcept>

namespace
{
    constexpr int kSchemaVersion = 2;

    constexpr const char* kSchema = R"sql(
        CREATE TABLE departments (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            name        TEXT NOT NULL UNIQUE COLLATE NOCASE,
            description TEXT,
            created_at  TEXT NOT NULL
        );

        CREATE TABLE employees (
            id            INTEGER PRIMARY KEY AUTOINCREMENT,
            department_id INTEGER NOT NULL REFERENCES departments(id),
            code          TEXT NOT NULL UNIQUE COLLATE NOCASE,
            full_name     TEXT NOT NULL,
            position      TEXT NOT NULL,
            active        INTEGER NOT NULL CHECK (active IN (0, 1)),
            created_at    TEXT NOT NULL
        );
        CREATE INDEX employees_department ON employees(department_id);

        CREATE TABLE attendance (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            employee_id INTEGER NOT NULL REFERENCES employees(id),
            check_in    TEXT NOT NULL,
            check_out   TEXT
        );
        CREATE INDEX attendance_employee ON attendance(employee_id);
        -- An employee can only be inside once.
        CREATE UNIQUE INDEX attendance_open ON attendance(employee_id) WHERE check_out IS NULL;

        CREATE TABLE products (
            id                INTEGER PRIMARY KEY AUTOINCREMENT,
            department_id     INTEGER NOT NULL REFERENCES departments(id),
            sku               TEXT NOT NULL UNIQUE COLLATE NOCASE,
            name              TEXT NOT NULL,
            category          TEXT NOT NULL,
            unit              TEXT NOT NULL,
            min_stock         REAL NOT NULL CHECK (min_stock >= 0),
            min_temperature_c REAL,
            max_temperature_c REAL,
            created_at        TEXT NOT NULL
        );
        CREATE INDEX products_department ON products(department_id);

        CREATE TABLE batches (
            id              INTEGER PRIMARY KEY AUTOINCREMENT,
            product_id      INTEGER NOT NULL REFERENCES products(id),
            lot_code        TEXT NOT NULL COLLATE NOCASE,
            quantity        REAL NOT NULL CHECK (quantity >= 0),
            production_date TEXT NOT NULL,
            expiration_date TEXT NOT NULL,
            status          TEXT NOT NULL CHECK (status IN ('quarantine', 'approved', 'rejected')),
            created_at      TEXT NOT NULL,
            UNIQUE (product_id, lot_code)
        );
        CREATE INDEX batches_expiration ON batches(expiration_date);

        CREATE TABLE stock_movements (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            batch_id    INTEGER NOT NULL REFERENCES batches(id),
            employee_id INTEGER REFERENCES employees(id),
            type        TEXT NOT NULL CHECK (type IN ('in', 'out', 'waste')),
            quantity    REAL NOT NULL CHECK (quantity > 0),
            balance     REAL NOT NULL CHECK (balance >= 0),
            reason      TEXT,
            created_at  TEXT NOT NULL
        );
        CREATE INDEX stock_movements_batch ON stock_movements(batch_id);
        CREATE INDEX stock_movements_employee ON stock_movements(employee_id);

        CREATE TABLE quality_checks (
            id            INTEGER PRIMARY KEY AUTOINCREMENT,
            batch_id      INTEGER NOT NULL REFERENCES batches(id),
            inspector_id  INTEGER NOT NULL REFERENCES employees(id),
            temperature_c REAL NOT NULL,
            packaging_ok  INTEGER NOT NULL CHECK (packaging_ok IN (0, 1)),
            label_ok      INTEGER NOT NULL CHECK (label_ok IN (0, 1)),
            result        TEXT NOT NULL CHECK (result IN ('approved', 'rejected')),
            failures      TEXT NOT NULL,
            notes         TEXT,
            created_at    TEXT NOT NULL
        );
        CREATE INDEX quality_checks_batch ON quality_checks(batch_id);
        CREATE INDEX quality_checks_inspector ON quality_checks(inspector_id);

        CREATE TABLE activity_log (
            id         INTEGER PRIMARY KEY AUTOINCREMENT,
            kind       TEXT NOT NULL CHECK (kind IN ('input', 'output', 'department')),
            department TEXT,
            message    TEXT NOT NULL,
            created_at TEXT NOT NULL
        );
    )sql";

    // Added on top of schema 1. Existing department rows are left untouched.
    constexpr const char* kSchemaV2 = R"sql(
        CREATE TABLE users (
            id                   INTEGER PRIMARY KEY AUTOINCREMENT,
            username             TEXT NOT NULL UNIQUE COLLATE NOCASE,
            password_hash        TEXT NOT NULL,
            role                 TEXT NOT NULL CHECK (role IN ('admin', 'manager', 'operator', 'inspector', 'viewer')),
            active               INTEGER NOT NULL CHECK (active IN (0, 1)),
            must_change_password INTEGER NOT NULL CHECK (must_change_password IN (0, 1)),
            mfa_enabled          INTEGER NOT NULL CHECK (mfa_enabled IN (0, 1)),
            mfa_secret           TEXT,
            failed_logins        INTEGER NOT NULL,
            locked_until         INTEGER NOT NULL,
            created_at           TEXT NOT NULL
        );

        CREATE TABLE sessions (
            id                 INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id            INTEGER NOT NULL REFERENCES users(id),
            access_hash        TEXT NOT NULL UNIQUE,
            refresh_hash       TEXT NOT NULL UNIQUE,
            previous_refresh   TEXT,
            access_expires     INTEGER NOT NULL,
            refresh_expires    INTEGER NOT NULL,
            last_seen          INTEGER NOT NULL,
            revoked            INTEGER NOT NULL CHECK (revoked IN (0, 1)),
            created_at         TEXT NOT NULL
        );
        CREATE INDEX sessions_user ON sessions(user_id);

        CREATE TABLE mfa_challenges (
            token_hash  TEXT PRIMARY KEY,
            user_id     INTEGER NOT NULL REFERENCES users(id),
            expires     INTEGER NOT NULL
        );

        CREATE TABLE recovery_codes (
            id         INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id    INTEGER NOT NULL REFERENCES users(id),
            code_hash  TEXT NOT NULL,
            used       INTEGER NOT NULL CHECK (used IN (0, 1))
        );
        CREATE INDEX recovery_codes_user ON recovery_codes(user_id);

        CREATE TABLE password_resets (
            token_hash  TEXT PRIMARY KEY,
            user_id     INTEGER NOT NULL REFERENCES users(id),
            expires     INTEGER NOT NULL,
            used        INTEGER NOT NULL CHECK (used IN (0, 1))
        );

        CREATE TABLE audit_events (
            id         INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id    INTEGER REFERENCES users(id),
            action     TEXT NOT NULL,
            detail     TEXT,
            ip         TEXT,
            created_at TEXT NOT NULL
        );
        CREATE INDEX audit_events_created ON audit_events(created_at);

        CREATE TABLE idempotency_keys (
            user_id      INTEGER NOT NULL REFERENCES users(id),
            key          TEXT NOT NULL,
            method       TEXT NOT NULL,
            path         TEXT NOT NULL,
            request_hash TEXT NOT NULL,
            status       INTEGER NOT NULL,
            body         TEXT NOT NULL,
            created      INTEGER NOT NULL,
            PRIMARY KEY (user_id, key)
        );

        CREATE INDEX batches_product ON batches(product_id);
        CREATE INDEX batches_status ON batches(status);
        CREATE INDEX products_name ON products(name);
        CREATE INDEX employees_name ON employees(full_name);
        CREATE INDEX attendance_check_in ON attendance(check_in);
    )sql";

    const std::string& withParentFolder(const std::string& path)
    {
        const auto folder = std::filesystem::path(path).parent_path();
        if (path != ":memory:" && !folder.empty()) std::filesystem::create_directories(folder);
        return path;
    }
}

Database::Database(const std::string& path)
    : connection_(withParentFolder(path), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE, 5000)
{
    connection_.exec("PRAGMA journal_mode = WAL");
    connection_.exec("PRAGMA foreign_keys = ON");

    const int version = connection_.execAndGet("PRAGMA user_version").getInt();
    if (version > kSchemaVersion)
    {
        throw std::runtime_error("The database was created by a newer version of this program");
    }
    if (version == 1 && path != ":memory:")
    {
        const auto backup = path + ".v1.bak";
        if (!std::filesystem::exists(backup))
        {
            // VACUUM INTO copies a consistent snapshot while the database is open.
            std::string quoted = backup;
            for (std::size_t at = 0; (at = quoted.find('\'', at)) != std::string::npos; at += 2) quoted.insert(at, 1, '\'');
            connection_.exec("VACUUM INTO '" + quoted + "'");
        }
    }
    if (version == 0)
    {
        SQLite::Transaction transaction(connection_);
        connection_.exec(kSchema);
        connection_.exec(kSchemaV2);
        connection_.exec("PRAGMA user_version = " + std::to_string(kSchemaVersion));
        transaction.commit();
    }
    else if (version == 1)
    {
        SQLite::Transaction transaction(connection_);
        connection_.exec(kSchemaV2);
        connection_.exec("PRAGMA user_version = " + std::to_string(kSchemaVersion));
        transaction.commit();
    }
}
