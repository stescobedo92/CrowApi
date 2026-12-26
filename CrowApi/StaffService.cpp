#include "StaffService.h"

#include "BodyReader.h"
#include "DateTime.h"

namespace
{
    const std::string kDepartment = "SELECT id, name, description, created_at FROM departments";

    const std::string kEmployee = R"sql(
        SELECT e.id, e.department_id, d.name AS department_name, e.code, e.full_name,
               e.position, e.active, e.created_at
        FROM employees e
        JOIN departments d ON d.id = e.department_id)sql";

    const std::string kAttendance = R"sql(
        SELECT a.id, a.employee_id, e.full_name AS employee_name, e.department_id, a.check_in, a.check_out,
               (CAST(strftime('%s', a.check_out) AS INTEGER) - CAST(strftime('%s', a.check_in) AS INTEGER)) / 60
                   AS worked_minutes
        FROM attendance a
        JOIN employees e ON e.id = a.employee_id)sql";

    struct DepartmentInput
    {
        std::string name;
        std::optional<std::string> description;
    };

    DepartmentInput readDepartment(const Json& body)
    {
        BodyReader reader(body);
        reader.rejectUnknown({"name", "description"});
        DepartmentInput input{reader.text("name"), reader.optionalText("description")};
        reader.throwIfInvalid();
        return input;
    }

    struct EmployeeInput
    {
        std::int64_t departmentId;
        std::string code;
        std::string fullName;
        std::string position;
        bool active;
    };

    EmployeeInput readEmployee(SQLite::Database& db, const Json& body)
    {
        BodyReader reader(body);
        reader.rejectUnknown({"department_id", "code", "full_name", "position", "active"});
        EmployeeInput input{
            reader.id("department_id"),
            reader.text("code", 30),
            reader.text("full_name"),
            reader.text("position"),
            reader.booleanOr("active", true)};

        sql::Filter department;
        department.add("id = ?", input.departmentId);
        if (input.departmentId > 0 && !sql::findOne(db, kDepartment, department))
        {
            reader.addError("department_id", "there is no such department");
        }
        reader.throwIfInvalid();
        return input;
    }

    sql::Filter openAttendance(std::int64_t employeeId)
    {
        sql::Filter filter;
        filter.add("employee_id = ?", employeeId);
        filter.add("check_out IS NULL");
        return filter;
    }
}

Json StaffService::listDepartments(const sql::Page& page, const std::optional<std::string>& query, const std::string& orderBy)
{
    sql::Filter where;
    if (query) where.add("name LIKE ? ESCAPE '\\'", *query + "%");
    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kDepartment, where, orderBy, page);
    });
}

Json StaffService::getDepartment(std::int64_t id)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::getById(db, kDepartment, "department", id);
    });
}

Json StaffService::createDepartment(const Json& body)
{
    const auto input = readDepartment(body);
    return database_.write([&](SQLite::Database& db) {
        const auto id = sql::insert(db,
            "INSERT INTO departments (name, description, created_at) VALUES (?, ?, ?)",
            {input.name, sql::orNull(input.description), nowIso()});
        return sql::getById(db, kDepartment, "department", id);
    });
}

Json StaffService::updateDepartment(std::int64_t id, const Json& body)
{
    const auto input = readDepartment(body);
    return database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE departments SET name = ?, description = ? WHERE id = ?",
            {input.name, sql::orNull(input.description), id});
        return sql::getById(db, kDepartment, "department", id);
    });
}

void StaffService::deleteDepartment(std::int64_t id)
{
    database_.write([&](SQLite::Database& db) {
        if (sql::execute(db, "DELETE FROM departments WHERE id = ?", {id}) == 0)
        {
            throw ApiError::notFound("department", id);
        }
    });
}

Json StaffService::listEmployees(const EmployeeFilter& filter, const sql::Page& page)
{
    sql::Filter where;
    where.addIf("department_id = ?", filter.departmentId);
    if (filter.active) where.add(*filter.active ? "active = 1" : "active = 0");
    if (filter.query) where.add("(full_name LIKE ? ESCAPE '\\' OR code LIKE ? ESCAPE '\\')", *filter.query + "%", *filter.query + "%");

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kEmployee, where, filter.orderBy, page);
    });
}

Json StaffService::getEmployee(std::int64_t id)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::getById(db, kEmployee, "employee", id);
    });
}

Json StaffService::createEmployee(const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        const auto input = readEmployee(db, body);
        const auto id = sql::insert(db, R"sql(
            INSERT INTO employees (department_id, code, full_name, position, active, created_at)
            VALUES (?, ?, ?, ?, ?, ?))sql",
            {input.departmentId, input.code, input.fullName, input.position,
             static_cast<std::int64_t>(input.active), nowIso()});
        return sql::getById(db, kEmployee, "employee", id);
    });
}

Json StaffService::updateEmployee(std::int64_t id, const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        sql::getById(db, kEmployee, "employee", id);
        const auto input = readEmployee(db, body);
        sql::execute(db, R"sql(
            UPDATE employees SET department_id = ?, code = ?, full_name = ?, position = ?, active = ?
            WHERE id = ?)sql",
            {input.departmentId, input.code, input.fullName, input.position,
             static_cast<std::int64_t>(input.active), id});
        return sql::getById(db, kEmployee, "employee", id);
    });
}

void StaffService::deleteEmployee(std::int64_t id)
{
    database_.write([&](SQLite::Database& db) {
        if (sql::execute(db, "DELETE FROM employees WHERE id = ?", {id}) == 0)
        {
            throw ApiError::notFound("employee", id);
        }
    });
}

Json StaffService::checkIn(std::int64_t employeeId)
{
    return database_.write([&](SQLite::Database& db) {
        const auto employee = sql::getById(db, kEmployee, "employee", employeeId);
        if (!employee["active"].get<bool>())
        {
            throw ApiError::conflict("employee_inactive", "The employee is inactive");
        }
        if (sql::findOne(db, kAttendance, openAttendance(employeeId)))
        {
            throw ApiError::conflict("already_checked_in", "The employee is already checked in");
        }

        const auto id = sql::insert(db, "INSERT INTO attendance (employee_id, check_in) VALUES (?, ?)",
            {employeeId, nowIso()});
        return sql::getById(db, kAttendance, "attendance record", id);
    });
}

Json StaffService::checkOut(std::int64_t employeeId)
{
    return database_.write([&](SQLite::Database& db) {
        sql::getById(db, kEmployee, "employee", employeeId);
        const auto open = sql::findOne(db, kAttendance, openAttendance(employeeId));
        if (!open)
        {
            throw ApiError::conflict("not_checked_in", "The employee is not checked in");
        }

        const auto id = (*open)["id"].get<std::int64_t>();
        sql::execute(db, "UPDATE attendance SET check_out = ? WHERE id = ?", {nowIso(), id});
        return sql::getById(db, kAttendance, "attendance record", id);
    });
}

Json StaffService::listAttendance(const AttendanceFilter& filter, const sql::Page& page)
{
    sql::Filter where;
    where.addIf("employee_id = ?", filter.employeeId);
    where.addIf("department_id = ?", filter.departmentId);
    where.addIf("substr(check_in, 1, 10) = ?", filter.date);
    if (filter.open) where.add(*filter.open ? "check_out IS NULL" : "check_out IS NOT NULL");

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kAttendance, where, "id DESC", page);
    });
}
