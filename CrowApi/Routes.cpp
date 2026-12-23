#include "Routes.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>

#include <sqlite3.h>

#include "ApiError.h"
#include "DateTime.h"

namespace
{
    using crow::HTTPMethod;

    crow::response jsonResponse(int status, const Json& body)
    {
        // Text taken from a URL may not be valid UTF-8, and dump() would throw.
        return crow::response(status, "application/json", body.dump(-1, ' ', false, Json::error_handler_t::replace));
    }

    crow::response created(const std::string& collection, const Json& body)
    {
        auto response = jsonResponse(201, body);
        response.set_header("Location", collection + "/" + std::to_string(body["id"].get<std::int64_t>()));
        return response;
    }

    Json parseBody(const crow::request& request)
    {
        try
        {
            return Json::parse(request.body);
        }
        catch (const Json::exception&)
        {
            throw ApiError(400, "invalid_json", "The request body is not valid JSON");
        }
    }

    [[noreturn]] void rejectQuery(const std::string& name, const std::string& message)
    {
        throw ApiError::validation({{name, message}});
    }

    std::optional<std::string> queryText(const crow::request& request, const std::string& name)
    {
        const char* value = request.url_params.get(name);
        if (value == nullptr || *value == '\0') return std::nullopt;
        return std::string(value);
    }

    std::optional<std::int64_t> queryInt(const crow::request& request, const std::string& name,
                                         std::int64_t minimum, std::int64_t maximum)
    {
        const auto text = queryText(request, name);
        if (!text) return std::nullopt;

        std::int64_t value = 0;
        const char* end = text->data() + text->size();
        const auto [parsedUntil, error] = std::from_chars(text->data(), end, value);
        if (error != std::errc{} || parsedUntil != end || value < minimum || value > maximum)
        {
            rejectQuery(name, "must be an integer between " + std::to_string(minimum) + " and " + std::to_string(maximum));
        }
        return value;
    }

    std::optional<std::int64_t> queryId(const crow::request& request, const std::string& name)
    {
        return queryInt(request, name, 1, INT64_MAX);
    }

    std::optional<bool> queryBool(const crow::request& request, const std::string& name)
    {
        const auto text = queryText(request, name);
        if (!text) return std::nullopt;
        if (*text != "true" && *text != "false") rejectQuery(name, "must be true or false");
        return *text == "true";
    }

    std::optional<std::string> queryDate(const crow::request& request, const std::string& name)
    {
        const auto text = queryText(request, name);
        if (text && !isValidDate(*text)) rejectQuery(name, "must be a valid date in YYYY-MM-DD format");
        return text;
    }

    std::optional<std::string> queryOneOf(const crow::request& request, const std::string& name,
                                          std::initializer_list<const char*> allowed)
    {
        const auto text = queryText(request, name);
        if (text && std::find(allowed.begin(), allowed.end(), *text) == allowed.end())
        {
            std::string options;
            for (const char* option : allowed) options += (options.empty() ? "" : ", ") + std::string(option);
            rejectQuery(name, "must be one of: " + options);
        }
        return text;
    }

    sql::Page queryPage(const crow::request& request)
    {
        sql::Page page;
        page.limit = queryInt(request, "limit", 1, 200).value_or(page.limit);
        page.offset = queryInt(request, "offset", 0, INT64_MAX).value_or(page.offset);
        return page;
    }

    // Crow leaves percent-encoding in path parameters.
    std::string decodePath(const std::string& text)
    {
        std::string decoded;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            unsigned int byte = 0;
            if (text[i] == '%' && i + 2 < text.size())
            {
                const char* digits = text.data() + i + 1;
                const auto [parsedUntil, error] = std::from_chars(digits, digits + 2, byte, 16);
                if (error == std::errc{} && parsedUntil == digits + 2)
                {
                    decoded.push_back(static_cast<char>(byte));
                    i += 2;
                    continue;
                }
            }
            decoded.push_back(text[i]);
        }
        return decoded;
    }

    // Constraints are the last line of defence for uniqueness and references, so
    // the services rely on them instead of checking first.
    ApiError fromSqlite(const SQLite::Exception& error)
    {
        switch (error.getExtendedErrorCode())
        {
        case SQLITE_CONSTRAINT_UNIQUE:
        {
            // "UNIQUE constraint failed: batches.product_id, batches.lot_code"
            const std::string message = error.what();
            const std::string field = message.substr(message.find_last_of('.') + 1);
            return ApiError(409, "duplicate", "A record with that value already exists", {{field, "is already in use"}});
        }
        case SQLITE_CONSTRAINT_FOREIGNKEY:
            return ApiError::conflict("in_use", "It cannot be deleted because other records depend on it");
        default:
            CROW_LOG_ERROR << "SQLite: " << error.what();
            return ApiError(500, "internal_error", "Internal server error");
        }
    }

    void handleException(crow::response& response)
    {
        const auto send = [&response](const ApiError& error) {
            response = jsonResponse(error.status(), error.toJson());
        };
        try
        {
            throw;
        }
        catch (const ApiError& error)
        {
            send(error);
        }
        catch (const SQLite::Exception& error)
        {
            send(fromSqlite(error));
        }
        catch (const std::exception& error)
        {
            CROW_LOG_ERROR << "Unhandled error: " << error.what();
            send(ApiError(500, "internal_error", "Internal server error"));
        }
    }

    void registerStaff(App& app, StaffService& staff)
    {
        CROW_ROUTE(app, "/api/v1/departments").methods(HTTPMethod::Get)([&staff](const crow::request& request) {
            return jsonResponse(200, staff.listDepartments(queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/departments").methods(HTTPMethod::Post)([&staff](const crow::request& request) {
            return created("/api/v1/departments", staff.createDepartment(parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Get)([&staff](std::int64_t id) {
            return jsonResponse(200, staff.getDepartment(id));
        });
        CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Put)
            ([&staff](const crow::request& request, std::int64_t id) {
            return jsonResponse(200, staff.updateDepartment(id, parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Delete)([&staff](std::int64_t id) {
            staff.deleteDepartment(id);
            return crow::response(204);
        });

        CROW_ROUTE(app, "/api/v1/employees").methods(HTTPMethod::Get)([&staff](const crow::request& request) {
            const StaffService::EmployeeFilter filter{queryId(request, "department_id"), queryBool(request, "active")};
            return jsonResponse(200, staff.listEmployees(filter, queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/employees").methods(HTTPMethod::Post)([&staff](const crow::request& request) {
            return created("/api/v1/employees", staff.createEmployee(parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Get)([&staff](std::int64_t id) {
            return jsonResponse(200, staff.getEmployee(id));
        });
        CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Put)
            ([&staff](const crow::request& request, std::int64_t id) {
            return jsonResponse(200, staff.updateEmployee(id, parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Delete)([&staff](std::int64_t id) {
            staff.deleteEmployee(id);
            return crow::response(204);
        });

        CROW_ROUTE(app, "/api/v1/employees/<int>/check-in").methods(HTTPMethod::Post)([&staff](std::int64_t id) {
            return jsonResponse(201, staff.checkIn(id));
        });
        CROW_ROUTE(app, "/api/v1/employees/<int>/check-out").methods(HTTPMethod::Post)([&staff](std::int64_t id) {
            return jsonResponse(200, staff.checkOut(id));
        });
        CROW_ROUTE(app, "/api/v1/attendance").methods(HTTPMethod::Get)([&staff](const crow::request& request) {
            const StaffService::AttendanceFilter filter{
                queryId(request, "employee_id"), queryId(request, "department_id"),
                queryDate(request, "date"), queryBool(request, "open")};
            return jsonResponse(200, staff.listAttendance(filter, queryPage(request)));
        });
    }

    void registerInventory(App& app, InventoryService& inventory)
    {
        CROW_ROUTE(app, "/api/v1/products").methods(HTTPMethod::Get)([&inventory](const crow::request& request) {
            const InventoryService::ProductFilter filter{
                queryId(request, "department_id"), queryText(request, "category")};
            return jsonResponse(200, inventory.listProducts(filter, queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/products").methods(HTTPMethod::Post)([&inventory](const crow::request& request) {
            return created("/api/v1/products", inventory.createProduct(parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Get)([&inventory](std::int64_t id) {
            return jsonResponse(200, inventory.getProduct(id));
        });
        CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Put)
            ([&inventory](const crow::request& request, std::int64_t id) {
            return jsonResponse(200, inventory.updateProduct(id, parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Delete)([&inventory](std::int64_t id) {
            inventory.deleteProduct(id);
            return crow::response(204);
        });

        CROW_ROUTE(app, "/api/v1/batches").methods(HTTPMethod::Get)([&inventory](const crow::request& request) {
            const InventoryService::BatchFilter filter{
                queryId(request, "product_id"),
                queryOneOf(request, "status", {"quarantine", "approved", "rejected"}),
                queryBool(request, "expired")};
            return jsonResponse(200, inventory.listBatches(filter, queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/batches").methods(HTTPMethod::Post)([&inventory](const crow::request& request) {
            return created("/api/v1/batches", inventory.createBatch(parseBody(request)));
        });
        CROW_ROUTE(app, "/api/v1/batches/<int>").methods(HTTPMethod::Get)([&inventory](std::int64_t id) {
            return jsonResponse(200, inventory.getBatch(id));
        });

        CROW_ROUTE(app, "/api/v1/batches/<int>/movements").methods(HTTPMethod::Get)
            ([&inventory](const crow::request& request, std::int64_t id) {
            return jsonResponse(200, inventory.listMovements(id, queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/batches/<int>/movements").methods(HTTPMethod::Post)
            ([&inventory](const crow::request& request, std::int64_t id) {
            return jsonResponse(201, inventory.createMovement(id, parseBody(request)));
        });

        CROW_ROUTE(app, "/api/v1/batches/<int>/quality-checks").methods(HTTPMethod::Get)
            ([&inventory](const crow::request& request, std::int64_t id) {
            return jsonResponse(200, inventory.listQualityChecks(id, queryPage(request)));
        });
        CROW_ROUTE(app, "/api/v1/batches/<int>/quality-checks").methods(HTTPMethod::Post)
            ([&inventory](const crow::request& request, std::int64_t id) {
            return jsonResponse(201, inventory.createQualityCheck(id, parseBody(request)));
        });
    }

    void registerReports(App& app, Services& services)
    {
        CROW_ROUTE(app, "/api/v1/departments/<int>/summary").methods(HTTPMethod::Get)([&services](std::int64_t id) {
            return jsonResponse(200, services.reports.departmentSummary(id));
        });
        CROW_ROUTE(app, "/api/v1/reports/low-stock").methods(HTTPMethod::Get)
            ([&services](const crow::request& request) {
            return jsonResponse(200, services.inventory.lowStock(queryId(request, "department_id")));
        });
        CROW_ROUTE(app, "/api/v1/reports/expiring").methods(HTTPMethod::Get)
            ([&services](const crow::request& request) {
            const auto days = queryInt(request, "days", 0, 365).value_or(7);
            return jsonResponse(200, services.inventory.expiring(days, queryId(request, "department_id")));
        });
    }

    void registerOffice(App& app, OfficeFlow& office)
    {
        CROW_ROUTE(app, "/input").methods(HTTPMethod::Post)([&office]() {
            return jsonResponse(200, office.handleEntrance());
        });
        CROW_ROUTE(app, "/output").methods(HTTPMethod::Post)([&office]() {
            return jsonResponse(200, office.handleDeparture());
        });
        CROW_ROUTE(app, "/department/<string>").methods(HTTPMethod::Post)([&office](const std::string& department) {
            return jsonResponse(200, office.handleDepartment(decodePath(department)));
        });
        CROW_ROUTE(app, "/api/v1/activity").methods(HTTPMethod::Get)([&office](const crow::request& request) {
            return jsonResponse(200, office.listActivity(queryPage(request)));
        });
    }
}

void registerRoutes(App& app, Services& services)
{
    app.exception_handler(handleException);

    CROW_ROUTE(app, "/health").methods(HTTPMethod::Get)([]() {
        return jsonResponse(200, {{"status", "ok"}});
    });

    registerStaff(app, services.staff);
    registerInventory(app, services.inventory);
    registerReports(app, services);
    registerOffice(app, services.office);

    CROW_CATCHALL_ROUTE(app)([](crow::response& response) {
        const ApiError error = response.code == 405
            ? ApiError(405, "method_not_allowed", "The route exists but does not support that method")
            : ApiError(404, "route_not_found", "The route does not exist");
        response = jsonResponse(error.status(), error.toJson());
    });
}
