#include "Database.h"

#include <filesystem>
#include <stdexcept>

namespace
{
    constexpr int kSchemaVersion = 1;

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
    if (version == 0)
    {
        SQLite::Transaction transaction(connection_);
        connection_.exec(kSchema);
        connection_.exec("PRAGMA user_version = " + std::to_string(kSchemaVersion));
        transaction.commit();
    }
}
