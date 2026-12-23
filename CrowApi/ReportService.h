#pragma once

#include <cstdint>

#include "Database.h"
#include "Sql.h"

class ReportService
{
public:
    explicit ReportService(Database& database) : database_(database) {}

    // The current state of a department: staff, stock, batches and quality.
    Json departmentSummary(std::int64_t departmentId);

private:
    Database& database_;
};
