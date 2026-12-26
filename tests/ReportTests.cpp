#include "ApiTest.h"

using ReportTest = ApiTest;

TEST_F(ReportTest, LowStockListsTheShortestProductsFirst)
{
    const auto department = newDepartment();
    const auto inspector = newEmployee(department);
    newApprovedBatch(newProduct(department, "EXACT", 50), inspector, "L", 50);
    newApprovedBatch(newProduct(department, "SHORT", 50), inspector, "L", 40);
    newProduct(department, "NONE", 50);
    newProduct(newDepartment("Meat"), "FOREIGN", 50);

    const auto mine = get(path("/api/v1/reports/low-stock?department_id=", department)).body["data"];
    ASSERT_EQ(mine.size(), 2u);
    EXPECT_EQ(mine[0]["sku"], "NONE");
    EXPECT_EQ(mine[1]["sku"], "SHORT");
    EXPECT_EQ(get("/api/v1/reports/low-stock").body["pagination"]["total"], 3);
}

TEST_F(ReportTest, ExpiringListsTheSoonestBatchesFirst)
{
    const auto department = newDepartment();
    const auto inspector = newEmployee(department);
    const auto product = newProduct(department);
    newBatch(product, "LATER", 10, 30);
    newBatch(product, "SOON", 10, 7);
    newBatch(product, "EXPIRED", 10, -2);
    const auto empty = newApprovedBatch(product, inspector, "USED-UP", 10, 3);
    post(path("/api/v1/batches/", empty, "/movements"), {{"type", "out"}, {"quantity", 10}});

    const auto week = get("/api/v1/reports/expiring").body["data"];
    ASSERT_EQ(week.size(), 2u);
    EXPECT_EQ(week[0]["lot_code"], "EXPIRED");
    EXPECT_EQ(week[0]["days_left"], -2);
    EXPECT_EQ(week[1]["lot_code"], "SOON");
    EXPECT_EQ(week[1]["days_left"], 7);

    EXPECT_EQ(get("/api/v1/reports/expiring?days=30").body["data"].size(), 3u);
    EXPECT_EQ(get("/api/v1/reports/expiring?days=-1").invalidField(), "days");
}

TEST_F(ReportTest, SummarisesOneDepartment)
{
    const auto department = newDepartment();
    const auto inspector = newEmployee(department, "A");
    newEmployee(department, "B");
    post(path("/api/v1/employees/", inspector, "/check-in"));

    const auto product = newProduct(department, "P1", 50);
    newProduct(department, "P2", 0);
    newApprovedBatch(product, inspector, "GOOD", 20, 5);
    newBatch(product, "NEW", 20, 60);
    const auto bad = newBatch(product, "BAD", 20, 60);
    auto check = passingCheck(inspector);
    check["label_ok"] = false;
    post(path("/api/v1/batches/", bad, "/quality-checks"), check);

    // Another department must not be counted.
    const auto other = newDepartment("Meat");
    newBatch(newProduct(other, "P3"), "FOREIGN");

    const auto summary = get(path("/api/v1/departments/", department, "/summary")).body;
    EXPECT_EQ(summary["department"]["name"], "Dairy");
    EXPECT_EQ(summary["employees"], (Json{{"total", 2}, {"working", 2}, {"present", 1}}));
    EXPECT_EQ(summary["products"], (Json{{"total", 2}, {"low_stock", 1}}));
    EXPECT_EQ(summary["batches"], (Json{{"quarantine", 1}, {"approved", 1}, {"rejected", 1},
                                        {"past_expiration", 0}, {"expiring_in_7_days", 1}}));
    EXPECT_EQ(summary["quality_checks"],
              (Json{{"total", 2}, {"approved", 1}, {"rejected", 1}, {"approval_rate", 50.0}}));
}

TEST_F(ReportTest, SummarisesAnEmptyDepartment)
{
    const auto summary = get(path("/api/v1/departments/", newDepartment(), "/summary"));
    ASSERT_EQ(summary.status, 200);
    EXPECT_EQ(summary.body["employees"]["total"], 0);
    EXPECT_EQ(summary.body["batches"]["approved"], 0);
    EXPECT_TRUE(summary.body["quality_checks"]["approval_rate"].is_null());

    EXPECT_EQ(get("/api/v1/departments/999/summary").status, 404);
}
