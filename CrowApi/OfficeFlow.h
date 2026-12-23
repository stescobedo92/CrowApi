#pragma once

#include <string>

#include "Database.h"
#include "Sql.h"

// The original /input, /output and /department endpoints. They used to append to
// depto.txt and now write to the activity_log table.
class OfficeFlow
{
public:
    explicit OfficeFlow(Database& database) : database_(database) {}

    Json handleEntrance();
    Json handleDeparture();
    Json handleDepartment(const std::string& department);

    Json listActivity(const sql::Page& page);

private:
    Json save(const std::string& kind, const std::optional<std::string>& department, const std::string& text);

    Database& database_;
};
