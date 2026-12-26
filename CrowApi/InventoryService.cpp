#include "InventoryService.h"

#include <cmath>

#include "BodyReader.h"
#include "DateTime.h"

namespace
{
    // available_stock only counts what can actually be used today.
    const std::string kProduct = R"sql(
        SELECT p.id, p.department_id, p.sku, p.name, p.category, p.unit, p.min_stock,
               COALESCE((SELECT ROUND(SUM(b.quantity), 3)
                         FROM batches b
                         WHERE b.product_id = p.id
                           AND b.status = 'approved'
                           AND b.expiration_date >= date('now', 'localtime')), 0.0) AS available_stock,
               p.min_temperature_c, p.max_temperature_c, p.created_at
        FROM products p)sql";

    const std::string kBatch = R"sql(
        SELECT b.id, b.product_id, p.name AS product_name, p.department_id, b.lot_code, b.quantity, p.unit,
               b.production_date, b.expiration_date, b.expiration_date < date('now', 'localtime') AS expired,
               b.status, b.created_at
        FROM batches b
        JOIN products p ON p.id = b.product_id)sql";

    const std::string kMovement = R"sql(
        SELECT id, batch_id, employee_id, type, quantity, balance, reason, created_at
        FROM stock_movements)sql";

    const std::string kQualityCheck = R"sql(
        SELECT q.id, q.batch_id, q.inspector_id, e.full_name AS inspector_name, q.temperature_c,
               q.packaging_ok, q.label_ok, q.result, q.failures, q.notes, q.created_at
        FROM quality_checks q
        JOIN employees e ON e.id = q.inspector_id)sql";

    // Adds a field error when the body points at a row that does not exist.
    std::optional<Json> readReference(SQLite::Database& db, BodyReader& reader, const std::string& select,
                                      const std::string& field, std::int64_t id)
    {
        if (id < 1) return std::nullopt; // Already reported by the reader.
        sql::Filter filter;
        filter.add("id = ?", id);
        auto row = sql::findOne(db, select, filter);
        if (!row) reader.addError(field, "there is no record with that id");
        return row;
    }

    struct ProductInput
    {
        std::int64_t departmentId;
        std::string sku;
        std::string name;
        std::string category;
        std::string unit;
        double minStock;
        std::optional<double> minTemperature;
        std::optional<double> maxTemperature;
    };

    ProductInput readProduct(SQLite::Database& db, const Json& body)
    {
        BodyReader reader(body);
        reader.rejectUnknown({"department_id", "sku", "name", "category", "unit", "min_stock", "min_temperature_c", "max_temperature_c"});
        ProductInput input{
            reader.id("department_id"),
            reader.text("sku", 40),
            reader.text("name"),
            reader.text("category", 60),
            reader.oneOf("unit", {"kg", "g", "l", "ml", "unit", "box"}),
            reader.number("min_stock"),
            reader.optionalNumber("min_temperature_c"),
            reader.optionalNumber("max_temperature_c")};

        if (input.minStock < 0) reader.addError("min_stock", "cannot be negative");
        if (input.minTemperature && input.maxTemperature && *input.minTemperature > *input.maxTemperature)
        {
            reader.addError("max_temperature_c", "cannot be lower than min_temperature_c");
        }
        readReference(db, reader, "SELECT id FROM departments", "department_id", input.departmentId);
        reader.throwIfInvalid();
        return input;
    }

    std::int64_t addMovement(SQLite::Database& db, std::int64_t batchId, const std::optional<std::int64_t>& employeeId,
                             const std::string& type, double quantity, double balance,
                             const std::optional<std::string>& reason)
    {
        return sql::insert(db, R"sql(
            INSERT INTO stock_movements (batch_id, employee_id, type, quantity, balance, reason, created_at)
            VALUES (?, ?, ?, ?, ?, ?, ?))sql",
            {batchId, sql::orNull(employeeId), type, quantity, balance, sql::orNull(reason), nowIso()});
    }

    sql::Filter ofBatch(std::int64_t batchId)
    {
        sql::Filter filter;
        filter.add("batch_id = ?", batchId);
        return filter;
    }
}

Json InventoryService::listProducts(const ProductFilter& filter, const sql::Page& page)
{
    sql::Filter where;
    where.addIf("department_id = ?", filter.departmentId);
    where.addIf("category = ? COLLATE NOCASE", filter.category);
    if (filter.query)
    {
        const auto prefix = *filter.query + "%";
        where.add("(name LIKE ? ESCAPE '\\' OR sku LIKE ? ESCAPE '\\')", prefix, prefix);
    }

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kProduct, where, filter.orderBy, page);
    });
}

Json InventoryService::getProduct(std::int64_t id)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::getById(db, kProduct, "product", id);
    });
}

Json InventoryService::createProduct(const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        const auto input = readProduct(db, body);
        const auto id = sql::insert(db, R"sql(
            INSERT INTO products (department_id, sku, name, category, unit, min_stock,
                                  min_temperature_c, max_temperature_c, created_at)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?))sql",
            {input.departmentId, input.sku, input.name, input.category, input.unit, input.minStock,
             sql::orNull(input.minTemperature), sql::orNull(input.maxTemperature), nowIso()});
        return sql::getById(db, kProduct, "product", id);
    });
}

Json InventoryService::updateProduct(std::int64_t id, const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        sql::getById(db, kProduct, "product", id);
        const auto input = readProduct(db, body);
        sql::execute(db, R"sql(
            UPDATE products SET department_id = ?, sku = ?, name = ?, category = ?, unit = ?, min_stock = ?,
                                min_temperature_c = ?, max_temperature_c = ?
            WHERE id = ?)sql",
            {input.departmentId, input.sku, input.name, input.category, input.unit, input.minStock,
             sql::orNull(input.minTemperature), sql::orNull(input.maxTemperature), id});
        return sql::getById(db, kProduct, "product", id);
    });
}

void InventoryService::deleteProduct(std::int64_t id)
{
    database_.write([&](SQLite::Database& db) {
        if (sql::execute(db, "DELETE FROM products WHERE id = ?", {id}) == 0)
        {
            throw ApiError::notFound("product", id);
        }
    });
}

Json InventoryService::listBatches(const BatchFilter& filter, const sql::Page& page)
{
    sql::Filter where;
    where.addIf("product_id = ?", filter.productId);
    where.addIf("status = ?", filter.status);
    if (filter.expired) where.add(*filter.expired ? "expired = 1" : "expired = 0");

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kBatch, where, "id", page);
    });
}

Json InventoryService::getBatch(std::int64_t id)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::getById(db, kBatch, "batch", id);
    });
}

Json InventoryService::createBatch(const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        BodyReader reader(body);
        reader.rejectUnknown({"product_id", "lot_code", "quantity", "production_date", "expiration_date", "employee_id"});
        const auto productId = reader.id("product_id");
        const auto lotCode = reader.text("lot_code", 40);
        const auto quantity = reader.quantity("quantity");
        const auto productionDate = reader.date("production_date");
        const auto expirationDate = reader.date("expiration_date");
        const auto employeeId = reader.optionalId("employee_id");

        // ISO dates sort alphabetically. Either is empty if it was not valid.
        if (!productionDate.empty() && !expirationDate.empty() && expirationDate <= productionDate)
        {
            reader.addError("expiration_date", "must be after production_date");
        }
        readReference(db, reader, "SELECT id FROM products", "product_id", productId);
        if (employeeId) readReference(db, reader, "SELECT id FROM employees", "employee_id", *employeeId);
        reader.throwIfInvalid();

        const auto id = sql::insert(db, R"sql(
            INSERT INTO batches (product_id, lot_code, quantity, production_date, expiration_date, status, created_at)
            VALUES (?, ?, ?, ?, ?, 'quarantine', ?))sql",
            {productId, lotCode, quantity, productionDate, expirationDate, nowIso()});
        addMovement(db, id, employeeId, "in", quantity, quantity, "Batch registered");
        return sql::getById(db, kBatch, "batch", id);
    });
}

Json InventoryService::listMovements(std::int64_t batchId, const sql::Page& page)
{
    return database_.read([&](SQLite::Database& db) {
        sql::getById(db, kBatch, "batch", batchId);
        return sql::listPage(db, kMovement, ofBatch(batchId), "id DESC", page);
    });
}

Json InventoryService::createMovement(std::int64_t batchId, const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        const auto batch = sql::getById(db, kBatch, "batch", batchId);

        BodyReader reader(body);
        reader.rejectUnknown({"type", "quantity", "employee_id", "reason"});
        const auto type = reader.oneOf("type", {"in", "out", "waste"});
        const auto quantity = reader.quantity("quantity");
        const auto employeeId = reader.optionalId("employee_id");
        const auto reason = reader.optionalText("reason");
        if (employeeId) readReference(db, reader, "SELECT id FROM employees", "employee_id", *employeeId);
        reader.throwIfInvalid();

        const auto status = batch["status"].get<std::string>();
        const auto stock = batch["quantity"].get<double>();
        if (type == "in" && status == "rejected")
        {
            throw ApiError::conflict("batch_rejected", "Stock cannot be added to a rejected batch");
        }
        if (type == "out" && status != "approved")
        {
            throw ApiError::conflict("batch_not_approved", "The batch has not passed quality control");
        }
        if (type == "out" && batch["expired"].get<bool>())
        {
            throw ApiError::conflict("batch_expired", "The batch has expired; it can only be recorded as waste");
        }

        // Quantities have three decimals, so rounding removes binary leftovers such as 0.1 + 0.2.
        const double balance = std::round((type == "in" ? stock + quantity : stock - quantity) * 1000.0) / 1000.0;
        if (balance < 0)
        {
            throw ApiError::conflict("insufficient_stock", "The batch does not have enough stock");
        }

        sql::execute(db, "UPDATE batches SET quantity = ? WHERE id = ?", {balance, batchId});
        const auto id = addMovement(db, batchId, employeeId, type, quantity, balance, reason);
        return sql::getById(db, kMovement, "movement", id);
    });
}

Json InventoryService::listQualityChecks(std::int64_t batchId, const sql::Page& page)
{
    return database_.read([&](SQLite::Database& db) {
        sql::getById(db, kBatch, "batch", batchId);
        return sql::listPage(db, kQualityCheck, ofBatch(batchId), "id DESC", page);
    });
}

Json InventoryService::createQualityCheck(std::int64_t batchId, const Json& body)
{
    return database_.write([&](SQLite::Database& db) {
        const auto batch = sql::getById(db, kBatch, "batch", batchId);
        const auto product = sql::getById(db, kProduct, "product", batch["product_id"].get<std::int64_t>());

        BodyReader reader(body);
        reader.rejectUnknown({"inspector_id", "temperature_c", "packaging_ok", "label_ok", "notes"});
        const auto inspectorId = reader.id("inspector_id");
        const auto temperature = reader.number("temperature_c");
        const auto packagingOk = reader.boolean("packaging_ok");
        const auto labelOk = reader.boolean("label_ok");
        const auto notes = reader.optionalText("notes");
        const auto inspector = readReference(db, reader, "SELECT id, active FROM employees", "inspector_id", inspectorId);
        if (inspector && !(*inspector)["active"].get<bool>())
        {
            reader.addError("inspector_id", "the employee is inactive");
        }
        reader.throwIfInvalid();

        const auto& minimum = product["min_temperature_c"];
        const auto& maximum = product["max_temperature_c"];
        Json failures = Json::array();
        if ((!minimum.is_null() && temperature < minimum.get<double>()) ||
            (!maximum.is_null() && temperature > maximum.get<double>()))
        {
            failures.push_back("temperature_out_of_range");
        }
        if (!packagingOk) failures.push_back("packaging");
        if (!labelOk) failures.push_back("label");
        if (batch["expired"].get<bool>()) failures.push_back("expired");

        const std::string result = failures.empty() ? "approved" : "rejected";
        sql::execute(db, "UPDATE batches SET status = ? WHERE id = ?", {result, batchId});
        const auto id = sql::insert(db, R"sql(
            INSERT INTO quality_checks (batch_id, inspector_id, temperature_c, packaging_ok, label_ok,
                                        result, failures, notes, created_at)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?))sql",
            {batchId, inspectorId, temperature, static_cast<std::int64_t>(packagingOk),
             static_cast<std::int64_t>(labelOk), result, failures.dump(), sql::orNull(notes), nowIso()});
        return sql::getById(db, kQualityCheck, "quality check", id);
    });
}

Json InventoryService::lowStock(const std::optional<std::int64_t>& departmentId, const sql::Page& page)
{
    sql::Filter where;
    where.add("available_stock < min_stock");
    where.addIf("department_id = ?", departmentId);

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, kProduct, where, "available_stock - min_stock", page);
    });
}

Json InventoryService::expiring(std::int64_t days, const std::optional<std::int64_t>& departmentId, const sql::Page& page)
{
    const std::string select = R"sql(
        SELECT *, CAST(julianday(expiration_date) - julianday(date('now', 'localtime')) AS INTEGER) AS days_left
        FROM ()sql" + kBatch + ")";

    sql::Filter where;
    where.add("days_left <= ?", days);
    where.add("quantity > 0");
    where.add("status <> 'rejected'");
    where.addIf("department_id = ?", departmentId);

    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, select, where, "expiration_date, id", page);
    });
}
