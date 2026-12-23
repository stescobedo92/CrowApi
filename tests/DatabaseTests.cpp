#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "Database.h"
#include "DateTime.h"
#include "InventoryService.h"
#include "StaffService.h"

namespace
{
    class DatabaseFileTest : public ::testing::Test
    {
    protected:
        void SetUp() override { std::filesystem::remove_all(folder); }
        void TearDown() override { std::filesystem::remove_all(folder); }

        // One folder per test: ctest runs them in parallel processes.
        std::filesystem::path folder = std::filesystem::temp_directory_path() /
            (std::string("crowapi-") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::string file = (folder / "nested" / "test.db").string();
    };
}

TEST_F(DatabaseFileTest, KeepsTheDataAfterReopening)
{
    {
        Database database(file);
        StaffService(database).createDepartment({{"name", "Dairy"}});
    }
    Database database(file);
    EXPECT_EQ(StaffService(database).listDepartments({})["data"][0]["name"], "Dairy");
}

TEST_F(DatabaseFileTest, RefusesADatabaseFromANewerVersion)
{
    {
        Database database(file);
        database.read([](SQLite::Database& db) { return db.exec("PRAGMA user_version = 99"); });
    }
    EXPECT_THROW(Database{file}, std::runtime_error);
}

TEST(DatabaseTest, RollsBackWhenTheWorkFails)
{
    Database database(":memory:");
    EXPECT_THROW(database.write([](SQLite::Database& db) {
        sql::insert(db, "INSERT INTO departments (name, created_at) VALUES (?, ?)", {"X", nowIso()});
        throw std::runtime_error("failure");
    }), std::runtime_error);
    EXPECT_EQ(StaffService(database).listDepartments({})["pagination"]["total"], 0);
}

TEST(DatabaseTest, ConcurrentMovementsNeverOversell)
{
    Database database(":memory:");
    StaffService staff(database);
    InventoryService inventory(database);
    staff.createDepartment({{"name", "D"}});
    staff.createEmployee({{"department_id", 1}, {"code", "E"}, {"full_name", "E"}, {"position", "P"}});
    inventory.createProduct({{"department_id", 1}, {"sku", "S"}, {"name", "N"}, {"category", "C"},
                             {"unit", "kg"}, {"min_stock", 0}});
    inventory.createBatch({{"product_id", 1}, {"lot_code", "L"}, {"quantity", 50},
                           {"production_date", "2026-01-01"}, {"expiration_date", "9999-12-31"}});
    inventory.createQualityCheck(1, {{"inspector_id", 1}, {"temperature_c", 4},
                                     {"packaging_ok", true}, {"label_ok", true}});

    std::atomic<int> sold = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i)
    {
        threads.emplace_back([&] {
            for (int j = 0; j < 10; ++j)
            {
                try
                {
                    inventory.createMovement(1, {{"type", "out"}, {"quantity", 1}});
                    ++sold;
                }
                catch (const ApiError&)
                {
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();

    EXPECT_EQ(sold, 50);
    EXPECT_EQ(inventory.getBatch(1)["quantity"], 0.0);
}

TEST(DateTimeTest, RecognisesRealDates)
{
    EXPECT_TRUE(isValidDate("2026-12-23"));
    EXPECT_TRUE(isValidDate("2028-02-29"));
    for (const char* text : {"2026-02-29", "2026-13-01", "2026-1-01", "23-12-2026", "2026/12/23", "", "2026-12-2x"})
    {
        EXPECT_FALSE(isValidDate(text)) << text;
    }
}

TEST(DateTimeTest, NowHasAnOffset)
{
    const auto now = nowIso();
    ASSERT_EQ(now.size(), 25u) << now;
    EXPECT_TRUE(isValidDate(now.substr(0, 10)));
    EXPECT_EQ(now[22], ':');
}
