#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Database.h"
#include "Sql.h"

// Departments, their employees and the employees' attendance.
class StaffService
{
public:
    explicit StaffService(Database& database) : database_(database) {}

    Json listDepartments(const sql::Page& page, const std::optional<std::string>& query = {}, const std::string& orderBy = "id");
    Json getDepartment(std::int64_t id);
    Json createDepartment(const Json& body);
    Json updateDepartment(std::int64_t id, const Json& body);
    void deleteDepartment(std::int64_t id);

    struct EmployeeFilter
    {
        std::optional<std::int64_t> departmentId;
        std::optional<bool> active;
        std::optional<std::string> query;
        std::string orderBy = "id";
    };
    Json listEmployees(const EmployeeFilter& filter, const sql::Page& page);
    Json getEmployee(std::int64_t id);
    Json createEmployee(const Json& body);
    Json updateEmployee(std::int64_t id, const Json& body);
    void deleteEmployee(std::int64_t id);

    struct AttendanceFilter
    {
        std::optional<std::int64_t> employeeId;
        std::optional<std::int64_t> departmentId;
        std::optional<std::string> date;
        std::optional<bool> open;
    };
    Json checkIn(std::int64_t employeeId);
    Json checkOut(std::int64_t employeeId);
    Json listAttendance(const AttendanceFilter& filter, const sql::Page& page);

private:
    Database& database_;
};
