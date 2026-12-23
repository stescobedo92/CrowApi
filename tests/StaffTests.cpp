#include "ApiTest.h"

using StaffTest = ApiTest;

TEST_F(StaffTest, CreatesAndReadsADepartment)
{
    const auto created = post("/api/v1/departments", {{"name", "  Dairy "}, {"description", "Yogurts"}});
    ASSERT_EQ(created.status, 201);
    EXPECT_EQ(created.body["name"], "Dairy");
    EXPECT_EQ(created.location, path("/api/v1/departments/", created.body["id"].get<std::int64_t>()));

    const auto read = get(created.location);
    EXPECT_EQ(read.status, 200);
    EXPECT_EQ(read.body, created.body);
}

TEST_F(StaffTest, DepartmentNamesAreUniqueIgnoringCase)
{
    newDepartment("Meat");
    const auto reply = post("/api/v1/departments", {{"name", "MEAT"}});
    EXPECT_EQ(reply.status, 409);
    EXPECT_EQ(reply.errorCode(), "duplicate");
    EXPECT_EQ(reply.invalidField(), "name");
}

TEST_F(StaffTest, UpdatesADepartment)
{
    const auto id = newDepartment();
    const auto reply = put(path("/api/v1/departments/", id), {{"name", "Cheese"}});
    EXPECT_EQ(reply.status, 200);
    EXPECT_EQ(reply.body["name"], "Cheese");
    EXPECT_TRUE(reply.body["description"].is_null());
    EXPECT_EQ(put("/api/v1/departments/999", {{"name", "Other"}}).status, 404);
}

TEST_F(StaffTest, DeletesOnlyDepartmentsThatAreNotInUse)
{
    const auto used = newDepartment("Used");
    const auto empty = newDepartment("Empty");
    newEmployee(used);

    const auto refused = remove(path("/api/v1/departments/", used));
    EXPECT_EQ(refused.status, 409);
    EXPECT_EQ(refused.errorCode(), "in_use");

    EXPECT_EQ(remove(path("/api/v1/departments/", empty)).status, 204);
    EXPECT_EQ(get(path("/api/v1/departments/", empty)).status, 404);
    EXPECT_EQ(remove(path("/api/v1/departments/", empty)).status, 404);
}

TEST_F(StaffTest, ReportsEveryInvalidEmployeeFieldAtOnce)
{
    const auto reply = post("/api/v1/employees", {{"department_id", 0}, {"code", " "}, {"active", "yes"}});
    ASSERT_EQ(reply.status, 400);
    EXPECT_EQ(reply.errorCode(), "validation_error");

    std::vector<std::string> fields;
    for (const auto& detail : reply.body["error"]["details"]) fields.push_back(detail["field"]);
    EXPECT_EQ(fields, (std::vector<std::string>{"department_id", "code", "full_name", "position", "active"}));
}

TEST_F(StaffTest, RejectsAnEmployeeInAnUnknownDepartment)
{
    const auto reply = post("/api/v1/employees", employee(77, "EMP-1"));
    EXPECT_EQ(reply.status, 400);
    EXPECT_EQ(reply.invalidField(), "department_id");
}

TEST_F(StaffTest, FiltersEmployees)
{
    const auto dairy = newDepartment("Dairy");
    const auto meat = newDepartment("Meat");
    newEmployee(dairy, "A");
    const auto retired = newEmployee(dairy, "B");
    newEmployee(meat, "C");
    auto change = employee(dairy, "B");
    change["active"] = false;
    ASSERT_EQ(put(path("/api/v1/employees/", retired), change).status, 200);

    const auto working = get(path("/api/v1/employees?active=true&department_id=", dairy));
    ASSERT_EQ(working.body["data"].size(), 1u);
    EXPECT_EQ(working.body["data"][0]["code"], "A");
    EXPECT_EQ(working.body["data"][0]["department_name"], "Dairy");

    EXPECT_EQ(get("/api/v1/employees?active=false").body["pagination"]["total"], 1);
    EXPECT_EQ(get("/api/v1/employees").body["pagination"]["total"], 3);
}

TEST_F(StaffTest, ChecksInAndOut)
{
    const auto id = newEmployee(newDepartment());

    const auto in = post(path("/api/v1/employees/", id, "/check-in"));
    ASSERT_EQ(in.status, 201);
    EXPECT_EQ(in.body["employee_name"], "Ana Torres");
    EXPECT_TRUE(in.body["check_out"].is_null());
    EXPECT_TRUE(in.body["worked_minutes"].is_null());

    const auto out = post(path("/api/v1/employees/", id, "/check-out"));
    ASSERT_EQ(out.status, 200);
    EXPECT_EQ(out.body["id"], in.body["id"]);
    EXPECT_FALSE(out.body["check_out"].is_null());
    EXPECT_EQ(out.body["worked_minutes"], 0);

    // A new shift can start after leaving.
    EXPECT_EQ(post(path("/api/v1/employees/", id, "/check-in")).status, 201);
}

TEST_F(StaffTest, WorkedMinutesTakeTheUtcOffsetIntoAccount)
{
    const auto id = newEmployee(newDepartment());
    database.write([&](SQLite::Database& db) {
        // The clocks go back during the shift: 22:00 to 06:00 is nine hours.
        sql::insert(db, "INSERT INTO attendance (employee_id, check_in, check_out) VALUES (?, ?, ?)",
            {id, "2026-10-24T22:00:00+02:00", "2026-10-25T06:00:00+01:00"});
    });
    EXPECT_EQ(get("/api/v1/attendance").body["data"][0]["worked_minutes"], 540);
}

TEST_F(StaffTest, RejectsInconsistentAttendance)
{
    const auto department = newDepartment();
    const auto id = newEmployee(department);

    EXPECT_EQ(post(path("/api/v1/employees/", id, "/check-out")).errorCode(), "not_checked_in");
    ASSERT_EQ(post(path("/api/v1/employees/", id, "/check-in")).status, 201);
    const auto again = post(path("/api/v1/employees/", id, "/check-in"));
    EXPECT_EQ(again.status, 409);
    EXPECT_EQ(again.errorCode(), "already_checked_in");

    auto retired = employee(department, "EMP-2");
    retired["active"] = false;
    const auto retiredId = post("/api/v1/employees", retired).body["id"].get<std::int64_t>();
    EXPECT_EQ(post(path("/api/v1/employees/", retiredId, "/check-in")).errorCode(), "employee_inactive");

    EXPECT_EQ(post("/api/v1/employees/999/check-in").status, 404);
}

TEST_F(StaffTest, FiltersAttendance)
{
    const auto department = newDepartment();
    const auto inside = newEmployee(department, "A");
    const auto left = newEmployee(department, "B");
    post(path("/api/v1/employees/", inside, "/check-in"));
    post(path("/api/v1/employees/", left, "/check-in"));
    post(path("/api/v1/employees/", left, "/check-out"));

    const auto open = get("/api/v1/attendance?open=true");
    ASSERT_EQ(open.body["data"].size(), 1u);
    EXPECT_EQ(open.body["data"][0]["employee_id"], inside);
    EXPECT_EQ(get("/api/v1/attendance?open=false").body["pagination"]["total"], 1);
    EXPECT_EQ(get("/api/v1/attendance?date=" + today()).body["pagination"]["total"], 2);
    EXPECT_EQ(get("/api/v1/attendance?date=2020-01-01").body["pagination"]["total"], 0);
    EXPECT_EQ(get(path("/api/v1/attendance?employee_id=", left)).body["pagination"]["total"], 1);
}

TEST_F(StaffTest, KeepsEmployeesWithHistory)
{
    const auto id = newEmployee(newDepartment());
    post(path("/api/v1/employees/", id, "/check-in"));
    EXPECT_EQ(remove(path("/api/v1/employees/", id)).errorCode(), "in_use");
}
