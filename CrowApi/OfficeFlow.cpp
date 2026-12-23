#include "OfficeFlow.h"

#include "DateTime.h"

Json OfficeFlow::handleEntrance()
{
    return save("input", std::nullopt, "Entry registered at ");
}

Json OfficeFlow::handleDeparture()
{
    return save("output", std::nullopt, "Exit registered at ");
}

Json OfficeFlow::handleDepartment(const std::string& department)
{
    return save("department", department, "Operation in department: " + department + " registered at ");
}

Json OfficeFlow::listActivity(const sql::Page& page)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, "SELECT id, kind, department, message, created_at FROM activity_log", {}, "id DESC", page);
    });
}

Json OfficeFlow::save(const std::string& kind, const std::optional<std::string>& department, const std::string& text)
{
    const std::string now = nowIso();
    // These messages have always shown the time as "2026-12-23 08:01:12".
    const std::string message = text + now.substr(0, 10) + " " + now.substr(11, 8);

    database_.write([&](SQLite::Database& db) {
        sql::insert(db, "INSERT INTO activity_log (kind, department, message, created_at) VALUES (?, ?, ?, ?)",
            {kind, sql::orNull(department), message, now});
    });
    return {{"message", message}};
}
