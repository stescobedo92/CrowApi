#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Database.h"
#include "Sql.h"

// Food products, their batches, stock movements and quality checks.
//
// A batch starts in quarantine and only a passing quality check releases it.
// Stock can leave for sale or production ("out") only from an approved batch
// that has not expired; "waste" can be recorded for any batch.
class InventoryService
{
public:
    explicit InventoryService(Database& database) : database_(database) {}

    struct ProductFilter
    {
        std::optional<std::int64_t> departmentId;
        std::optional<std::string> category;
        std::optional<std::string> query;
        std::string orderBy = "id";
    };
    Json listProducts(const ProductFilter& filter, const sql::Page& page);
    Json getProduct(std::int64_t id);
    Json createProduct(const Json& body);
    Json updateProduct(std::int64_t id, const Json& body);
    void deleteProduct(std::int64_t id);

    struct BatchFilter
    {
        std::optional<std::int64_t> productId;
        std::optional<std::string> status;
        std::optional<bool> expired;
    };
    Json listBatches(const BatchFilter& filter, const sql::Page& page);
    Json getBatch(std::int64_t id);
    Json createBatch(const Json& body);

    Json listMovements(std::int64_t batchId, const sql::Page& page);
    Json createMovement(std::int64_t batchId, const Json& body);

    Json listQualityChecks(std::int64_t batchId, const sql::Page& page);
    Json createQualityCheck(std::int64_t batchId, const Json& body);

    // Products whose usable stock is below their minimum.
    Json lowStock(const std::optional<std::int64_t>& departmentId, const sql::Page& page);

    // Batches with stock that expire within the given days, or already have.
    // Soonest first, which is the order they should be used in.
    Json expiring(std::int64_t days, const std::optional<std::int64_t>& departmentId, const sql::Page& page);

private:
    Database& database_;
};
