#include "ApiTest.h"

class InventoryTest : public ApiTest
{
protected:
    InventoryTest()
        : department(newDepartment()), inspector(newEmployee(department)), productId(newProduct(department))
    {
    }

    Reply move(std::int64_t batchId, const std::string& type, double quantity)
    {
        return post(path("/api/v1/batches/", batchId, "/movements"), {{"type", type}, {"quantity", quantity}});
    }

    Reply check(std::int64_t batchId, const Json& body)
    {
        return post(path("/api/v1/batches/", batchId, "/quality-checks"), body);
    }

    Json readBatch(std::int64_t id) { return get(path("/api/v1/batches/", id)).body; }
    Json readProduct() { return get(path("/api/v1/products/", productId)).body; }

    std::int64_t department;
    std::int64_t inspector;
    std::int64_t productId;
};

TEST_F(InventoryTest, ValidatesProducts)
{
    auto body = product(department, "X-1");
    body["unit"] = "tonnes";
    EXPECT_EQ(post("/api/v1/products", body).invalidField(), "unit");

    body = product(department, "X-1", -1);
    EXPECT_EQ(post("/api/v1/products", body).invalidField(), "min_stock");

    body = product(department, "X-1");
    body["min_temperature_c"] = 10;
    EXPECT_EQ(post("/api/v1/products", body).invalidField(), "max_temperature_c");

    EXPECT_EQ(post("/api/v1/products", product(department, "yog-1")).errorCode(), "duplicate");
}

TEST_F(InventoryTest, UpdatesFiltersAndDeletesProducts)
{
    auto cheese = product(department, "CHE-1");
    cheese["category"] = "Cheese";
    const auto cheeseId = post("/api/v1/products", cheese).body["id"].get<std::int64_t>();

    EXPECT_EQ(get("/api/v1/products?category=cheese").body["pagination"]["total"], 1);
    EXPECT_EQ(get("/api/v1/products").body["pagination"]["total"], 2);

    cheese.erase("min_temperature_c");
    const auto updated = put(path("/api/v1/products/", cheeseId), cheese);
    EXPECT_EQ(updated.status, 200);
    EXPECT_TRUE(updated.body["min_temperature_c"].is_null());

    newBatch(productId);
    EXPECT_EQ(remove(path("/api/v1/products/", productId)).errorCode(), "in_use");
    EXPECT_EQ(remove(path("/api/v1/products/", cheeseId)).status, 204);
}

TEST_F(InventoryTest, NewBatchesStartInQuarantineAndDoNotCountAsStock)
{
    const auto id = newBatch(productId, "L-1", 80);
    EXPECT_EQ(readBatch(id)["status"], "quarantine");
    EXPECT_EQ(readBatch(id)["expired"], false);
    EXPECT_EQ(readProduct()["available_stock"], 0.0);

    const auto movements = get(path("/api/v1/batches/", id, "/movements")).body["data"];
    ASSERT_EQ(movements.size(), 1u);
    EXPECT_EQ(movements[0]["type"], "in");
    EXPECT_EQ(movements[0]["balance"], 80.0);
}

TEST_F(InventoryTest, ValidatesBatches)
{
    auto body = batch(productId, "L-1", 10, 30);
    body["expiration_date"] = body["production_date"];
    EXPECT_EQ(post("/api/v1/batches", body).invalidField(), "expiration_date");

    body = batch(productId, "L-1", 10, 30);
    body["expiration_date"] = "2027-02-30";
    EXPECT_EQ(post("/api/v1/batches", body).invalidField(), "expiration_date");

    EXPECT_EQ(post("/api/v1/batches", batch(productId, "L-1", 0, 30)).invalidField(), "quantity");
    EXPECT_EQ(post("/api/v1/batches", batch(999, "L-1", 10, 30)).invalidField(), "product_id");
}

TEST_F(InventoryTest, LotCodesAreUniqueWithinAProduct)
{
    newBatch(productId, "L-1");
    const auto repeated = post("/api/v1/batches", batch(productId, "L-1", 10, 30));
    EXPECT_EQ(repeated.status, 409);
    EXPECT_EQ(repeated.invalidField(), "lot_code");

    newBatch(newProduct(department, "OTHER"), "L-1");
}

TEST_F(InventoryTest, APassingCheckReleasesTheBatch)
{
    const auto id = newBatch(productId, "L-1", 80);
    const auto reply = check(id, passingCheck(inspector));
    ASSERT_EQ(reply.status, 201);
    EXPECT_EQ(reply.body["result"], "approved");
    EXPECT_EQ(reply.body["failures"], Json::array());
    EXPECT_EQ(reply.body["inspector_name"], "Ana Torres");
    EXPECT_EQ(readBatch(id)["status"], "approved");
    EXPECT_EQ(readProduct()["available_stock"], 80.0);
}

TEST_F(InventoryTest, AFailingCheckRejectsTheBatchAndSaysWhy)
{
    const auto id = newBatch(productId);
    const auto reply = check(id, {{"inspector_id", inspector}, {"temperature_c", 9.5},
                                  {"packaging_ok", false}, {"label_ok", false}});
    ASSERT_EQ(reply.status, 201);
    EXPECT_EQ(reply.body["result"], "rejected");
    EXPECT_EQ(reply.body["failures"], (Json{"temperature_out_of_range", "packaging", "label"}));
    EXPECT_EQ(readBatch(id)["status"], "rejected");
    EXPECT_EQ(move(id, "in", 5).errorCode(), "batch_rejected");
}

TEST_F(InventoryTest, TemperatureLimitsAreInclusive)
{
    auto body = passingCheck(inspector);
    for (const double temperature : {2.0, 6.0})
    {
        body["temperature_c"] = temperature;
        EXPECT_EQ(check(newBatch(productId, std::to_string(temperature)), body).body["result"], "approved");
    }
    body["temperature_c"] = 6.1;
    EXPECT_EQ(check(newBatch(productId, "warm"), body).body["result"], "rejected");
}

TEST_F(InventoryTest, AnExpiredBatchCannotBeApproved)
{
    const auto id = newBatch(productId, "old", 10, -1);
    const auto reply = check(id, passingCheck(inspector));
    EXPECT_EQ(reply.body["result"], "rejected");
    EXPECT_EQ(reply.body["failures"], Json{"expired"});
}

TEST_F(InventoryTest, InactiveEmployeesCannotInspect)
{
    auto retired = employee(department, "EMP-9");
    retired["active"] = false;
    const auto retiredId = post("/api/v1/employees", retired).body["id"].get<std::int64_t>();
    EXPECT_EQ(check(newBatch(productId), passingCheck(retiredId)).invalidField(), "inspector_id");
}

TEST_F(InventoryTest, StockLeavesOnlyFromApprovedBatches)
{
    const auto id = newBatch(productId, "L-1", 50);
    EXPECT_EQ(move(id, "out", 10).errorCode(), "batch_not_approved");
    // Throwing it away is always possible.
    EXPECT_EQ(move(id, "waste", 10).status, 201);

    check(id, passingCheck(inspector));
    const auto out = move(id, "out", 15);
    ASSERT_EQ(out.status, 201);
    EXPECT_EQ(out.body["balance"], 25.0);
    EXPECT_EQ(readBatch(id)["quantity"], 25.0);
}

TEST_F(InventoryTest, StockCannotGoBelowZero)
{
    const auto id = newApprovedBatch(productId, inspector, "L-1", 10);
    const auto reply = move(id, "out", 10.001);
    EXPECT_EQ(reply.status, 409);
    EXPECT_EQ(reply.errorCode(), "insufficient_stock");
    EXPECT_EQ(readBatch(id)["quantity"], 10.0);

    EXPECT_EQ(move(id, "out", 10).body["balance"], 0.0);
}

TEST_F(InventoryTest, DecimalQuantitiesDoNotLeaveResidue)
{
    const auto id = newApprovedBatch(productId, inspector, "L-1", 0.3);
    EXPECT_EQ(move(id, "out", 0.1).status, 201);
    EXPECT_EQ(move(id, "out", 0.2).body["balance"], 0.0);
}

TEST_F(InventoryTest, ABatchCanBeUsedOnItsExpirationDateButNotLater)
{
    const auto lastDay = newApprovedBatch(productId, inspector, "today", 10, 0);
    EXPECT_EQ(readBatch(lastDay)["expired"], false);
    EXPECT_EQ(move(lastDay, "out", 1).status, 201);

    const auto id = newApprovedBatch(productId, inspector, "yesterday", 10, 5);
    database.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE batches SET expiration_date = ? WHERE id = ?", {daysFromToday(-1), id});
    });
    EXPECT_EQ(move(id, "out", 1).errorCode(), "batch_expired");
    EXPECT_EQ(move(id, "waste", 1).status, 201);
}

TEST_F(InventoryTest, FiltersBatches)
{
    newApprovedBatch(productId, inspector, "A");
    newBatch(productId, "B");
    newBatch(productId, "C", 10, -1);

    EXPECT_EQ(get("/api/v1/batches?status=approved").body["pagination"]["total"], 1);
    EXPECT_EQ(get("/api/v1/batches?expired=true").body["data"][0]["lot_code"], "C");
    EXPECT_EQ(get("/api/v1/batches?status=lost").invalidField(), "status");
}

TEST_F(InventoryTest, UnknownBatchesAreNotFound)
{
    EXPECT_EQ(get("/api/v1/batches/999").status, 404);
    EXPECT_EQ(get("/api/v1/batches/999/movements").status, 404);
    EXPECT_EQ(get("/api/v1/batches/999/quality-checks").status, 404);
    EXPECT_EQ(move(999, "in", 1).status, 404);
    EXPECT_EQ(check(999, passingCheck(inspector)).status, 404);
}
