#include "Routes.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#include <sqlite3.h>

#include "ApiError.h"
#include "Crypto.h"
#include "DateTime.h"

namespace
{
    using crow::HTTPMethod;

    std::mutex rateMutex;
    std::unordered_map<std::string, std::deque<std::int64_t>> rateHits;

    bool allowRequest(const std::string& key, int limit)
    {
        const auto now = unixNow();
        const std::scoped_lock lock(rateMutex);
        auto& hits = rateHits[key];
        while (!hits.empty() && hits.front() <= now - 60) hits.pop_front();
        if (static_cast<int>(hits.size()) >= limit) return false;
        hits.push_back(now);
        if (rateHits.size() > 10000) rateHits.clear();
        return true;
    }

    crow::response jsonResponse(int status, const Json& body)
    {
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

    std::string querySort(const crow::request& request, std::initializer_list<const char*> allowed, const std::string& fallback)
    {
        const auto text = queryText(request, "sort");
        if (!text) return fallback;
        std::string field = *text;
        const bool descending = !field.empty() && field.front() == '-';
        if (descending) field.erase(field.begin());
        if (std::find(allowed.begin(), allowed.end(), field) == allowed.end()) rejectQuery("sort", "is not a sortable field");
        return descending ? field + " DESC" : field;
    }

    std::optional<std::string> querySearch(const crow::request& request)
    {
        auto text = queryText(request, "q");
        if (!text) return std::nullopt;
        if (text->size() > 80) rejectQuery("q", "cannot be longer than 80 characters");
        std::string escaped;
        for (char ch : *text)
        {
            if (ch == '%' || ch == '_' || ch == '\\') escaped.push_back('\\');
            escaped.push_back(ch);
        }
        return escaped;
    }

    sql::Page queryPage(const crow::request& request)
    {
        sql::Page page;
        page.limit = queryInt(request, "limit", 1, 200).value_or(page.limit);
        page.offset = queryInt(request, "offset", 0, 100000).value_or(page.offset);
        return page;
    }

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

    std::string clientIp(const crow::request& request)
    {
        return request.remote_ip_address.empty() ? "local" : request.remote_ip_address;
    }

    Principal require(Services& services, const crow::request& request, Permission permission)
    {
        auto principal = services.auth.authenticate(request.get_header_value("Authorization"));
        if (principal.mustChangePassword)
        {
            throw ApiError(403, "password_change_required", "Change the temporary password before using the API");
        }
        if (!allows(principal.role, permission))
        {
            throw ApiError(403, "forbidden", "This account is not allowed to do that");
        }
        return principal;
    }

    crow::response idempotent(Services& services, const Principal& principal, const crow::request& request,
                              const std::function<crow::response()>& work)
    {
        const auto key = request.get_header_value("Idempotency-Key");
        if (key.empty()) return work();
        if (key.size() > 128) throw ApiError::validation({{"Idempotency-Key", "cannot be longer than 128 characters"}});
        const auto hash = crypto::sha256Hex(request.body);
        int status = 0;
        if (auto previous = services.auth.replay(principal, key, crow::method_name(request.method), request.url, hash, status))
        {
            return jsonResponse(status, *previous);
        }
        auto response = work();
        if (response.code >= 200 && response.code < 300)
        {
            services.auth.remember(principal, key, crow::method_name(request.method), request.url, hash, response.code, response.body);
        }
        return response;
    }

    ApiError fromSqlite(const SQLite::Exception& error)
    {
        switch (error.getExtendedErrorCode())
        {
        case SQLITE_CONSTRAINT_UNIQUE:
        {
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
        catch (const ApiError& error) { send(error); }
        catch (const SQLite::Exception& error) { send(fromSqlite(error)); }
        catch (const std::exception& error)
        {
            CROW_LOG_ERROR << "Unhandled error: " << error.what();
            send(ApiError(500, "internal_error", "Internal server error"));
        }
    }
}

void SecurityHeaders::before_handle(crow::request& request, crow::response& response, context&)
{
    if (request.body.size() > maxBodyBytes)
    {
        response = jsonResponse(413, ApiError(413, "payload_too_large", "The request body is too large").toJson());
        response.end();
        return;
    }
    const bool authRoute = request.url.rfind("/api/v1/auth/", 0) == 0;
    const int limit = authRoute ? authLimit : apiLimit;
    if (!allowRequest(request.remote_ip_address + (authRoute ? "|auth" : "|api"), limit))
    {
        response = jsonResponse(429, ApiError(429, "rate_limited", "Too many requests").toJson());
        response.end();
    }
}

void SecurityHeaders::after_handle(crow::request& request, crow::response& response, context&)
{
    response.set_header("X-Content-Type-Options", "nosniff");
    response.set_header("Referrer-Policy", "no-referrer");
    response.set_header("X-Frame-Options", "DENY");
    response.set_header("Cache-Control", "no-store");
    const auto origin = request.get_header_value("Origin");
    if (!origin.empty() && std::find(origins.begin(), origins.end(), origin) != origins.end())
    {
        response.set_header("Access-Control-Allow-Origin", origin);
        response.set_header("Vary", "Origin");
        response.set_header("Access-Control-Allow-Headers", "Authorization, Content-Type, Idempotency-Key");
        response.set_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
    }
}

void registerRoutes(App& app, Services& services)
{
    app.exception_handler(handleException);

    CROW_ROUTE(app, "/health").methods(HTTPMethod::Get)([]() {
        return jsonResponse(200, {{"status", "ok"}});
    });

    CROW_ROUTE(app, "/api/v1/auth/login").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        return jsonResponse(200, services.auth.login(parseBody(request), clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/auth/mfa").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        return jsonResponse(200, services.auth.completeMfa(parseBody(request), clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/auth/refresh").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        return jsonResponse(200, services.auth.refresh(parseBody(request)));
    });
    CROW_ROUTE(app, "/api/v1/auth/password-reset").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        services.auth.completeReset(parseBody(request), clientIp(request));
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/auth/logout").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = services.auth.authenticate(request.get_header_value("Authorization"));
        services.auth.logout(principal, clientIp(request));
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/auth/logout-all").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = services.auth.authenticate(request.get_header_value("Authorization"));
        services.auth.logoutAll(principal, clientIp(request));
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/auth/me").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        const auto principal = services.auth.authenticate(request.get_header_value("Authorization"));
        return jsonResponse(200, services.auth.me(principal));
    });
    CROW_ROUTE(app, "/api/v1/auth/password").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = services.auth.authenticate(request.get_header_value("Authorization"));
        return jsonResponse(200, services.auth.changePassword(principal, parseBody(request), clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/auth/sessions").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::read);
        return jsonResponse(200, services.auth.listSessions(principal));
    });
    CROW_ROUTE(app, "/api/v1/auth/sessions/<int>").methods(HTTPMethod::Delete)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::read);
        services.auth.revokeSession(principal, id, clientIp(request));
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/auth/mfa/setup").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::read);
        return jsonResponse(200, services.auth.beginMfa(principal));
    });
    CROW_ROUTE(app, "/api/v1/auth/mfa/confirm").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::read);
        return jsonResponse(200, services.auth.confirmMfa(principal, parseBody(request), clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/auth/mfa/disable").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::read);
        services.auth.disableMfa(principal, parseBody(request), clientIp(request));
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/auth/recovery-codes").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::read);
        return jsonResponse(200, services.auth.newRecoveryCodes(principal, parseBody(request), clientIp(request)));
    });

    CROW_ROUTE(app, "/api/v1/users").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::admin);
        return jsonResponse(200, services.auth.listUsers(queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/users").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::admin);
        return created("/api/v1/users", services.auth.createUser(parseBody(request), principal, clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/users/<int>").methods(HTTPMethod::Put)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::admin);
        return jsonResponse(200, services.auth.updateUser(id, parseBody(request), principal, clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/users/<int>/password-reset").methods(HTTPMethod::Post)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::admin);
        return jsonResponse(200, services.auth.issueReset(id, principal, clientIp(request)));
    });
    CROW_ROUTE(app, "/api/v1/audit").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::admin);
        return jsonResponse(200, services.auth.listAudit(queryPage(request)));
    });

    CROW_ROUTE(app, "/api/v1/departments").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.staff.listDepartments(queryPage(request), querySearch(request),
            querySort(request, {"id", "name"}, "id")));
    });
    CROW_ROUTE(app, "/api/v1/departments").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::catalog);
        return idempotent(services, principal, request, [&] {
            return created("/api/v1/departments", services.staff.createDepartment(parseBody(request)));
        });
    });
    CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.staff.getDepartment(id));
    });
    CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Put)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::catalog);
        return jsonResponse(200, services.staff.updateDepartment(id, parseBody(request)));
    });
    CROW_ROUTE(app, "/api/v1/departments/<int>").methods(HTTPMethod::Delete)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::remove);
        services.staff.deleteDepartment(id);
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/departments/<int>/summary").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.reports.departmentSummary(id));
    });

    CROW_ROUTE(app, "/api/v1/employees").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        StaffService::EmployeeFilter filter{queryId(request, "department_id"), queryBool(request, "active")};
        filter.query = querySearch(request);
        filter.orderBy = querySort(request, {"id", "full_name", "code"}, "id");
        return jsonResponse(200, services.staff.listEmployees(filter, queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/employees").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::catalog);
        return idempotent(services, principal, request, [&] {
            return created("/api/v1/employees", services.staff.createEmployee(parseBody(request)));
        });
    });
    CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.staff.getEmployee(id));
    });
    CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Put)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::catalog);
        return jsonResponse(200, services.staff.updateEmployee(id, parseBody(request)));
    });
    CROW_ROUTE(app, "/api/v1/employees/<int>").methods(HTTPMethod::Delete)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::remove);
        services.staff.deleteEmployee(id);
        return crow::response(204);
    });
    CROW_ROUTE(app, "/api/v1/employees/<int>/check-in").methods(HTTPMethod::Post)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::attendance);
        return idempotent(services, principal, request, [&] {
            return jsonResponse(201, services.staff.checkIn(id));
        });
    });
    CROW_ROUTE(app, "/api/v1/employees/<int>/check-out").methods(HTTPMethod::Post)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::attendance);
        return jsonResponse(200, services.staff.checkOut(id));
    });
    CROW_ROUTE(app, "/api/v1/attendance").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        const StaffService::AttendanceFilter filter{
            queryId(request, "employee_id"), queryId(request, "department_id"),
            queryDate(request, "date"), queryBool(request, "open")};
        return jsonResponse(200, services.staff.listAttendance(filter, queryPage(request)));
    });

    CROW_ROUTE(app, "/api/v1/products").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        InventoryService::ProductFilter filter{queryId(request, "department_id"), queryText(request, "category")};
        filter.query = querySearch(request);
        filter.orderBy = querySort(request, {"id", "name", "sku"}, "id");
        return jsonResponse(200, services.inventory.listProducts(filter, queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/products").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::catalog);
        return idempotent(services, principal, request, [&] {
            return created("/api/v1/products", services.inventory.createProduct(parseBody(request)));
        });
    });
    CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.inventory.getProduct(id));
    });
    CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Put)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::catalog);
        return jsonResponse(200, services.inventory.updateProduct(id, parseBody(request)));
    });
    CROW_ROUTE(app, "/api/v1/products/<int>").methods(HTTPMethod::Delete)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::remove);
        services.inventory.deleteProduct(id);
        return crow::response(204);
    });

    CROW_ROUTE(app, "/api/v1/batches").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        const InventoryService::BatchFilter filter{
            queryId(request, "product_id"),
            queryOneOf(request, "status", {"quarantine", "approved", "rejected"}),
            queryBool(request, "expired")};
        return jsonResponse(200, services.inventory.listBatches(filter, queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/batches").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        const auto principal = require(services, request, Permission::stock);
        return idempotent(services, principal, request, [&] {
            return created("/api/v1/batches", services.inventory.createBatch(parseBody(request)));
        });
    });
    CROW_ROUTE(app, "/api/v1/batches/<int>").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.inventory.getBatch(id));
    });
    CROW_ROUTE(app, "/api/v1/batches/<int>/movements").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.inventory.listMovements(id, queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/batches/<int>/movements").methods(HTTPMethod::Post)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::stock);
        return idempotent(services, principal, request, [&] {
            return jsonResponse(201, services.inventory.createMovement(id, parseBody(request)));
        });
    });
    CROW_ROUTE(app, "/api/v1/batches/<int>/quality-checks").methods(HTTPMethod::Get)([&services](const crow::request& request, std::int64_t id) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.inventory.listQualityChecks(id, queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/batches/<int>/quality-checks").methods(HTTPMethod::Post)([&services](const crow::request& request, std::int64_t id) {
        const auto principal = require(services, request, Permission::quality);
        return idempotent(services, principal, request, [&] {
            return jsonResponse(201, services.inventory.createQualityCheck(id, parseBody(request)));
        });
    });

    CROW_ROUTE(app, "/api/v1/reports/low-stock").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.inventory.lowStock(queryId(request, "department_id"), queryPage(request)));
    });
    CROW_ROUTE(app, "/api/v1/reports/expiring").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        const auto days = queryInt(request, "days", 0, 365).value_or(7);
        return jsonResponse(200, services.inventory.expiring(days, queryId(request, "department_id"), queryPage(request)));
    });

    CROW_ROUTE(app, "/input").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        require(services, request, Permission::attendance);
        return jsonResponse(200, services.office.handleEntrance());
    });
    CROW_ROUTE(app, "/output").methods(HTTPMethod::Post)([&services](const crow::request& request) {
        require(services, request, Permission::attendance);
        return jsonResponse(200, services.office.handleDeparture());
    });
    CROW_ROUTE(app, "/department/<string>").methods(HTTPMethod::Post)([&services](const crow::request& request, const std::string& department) {
        require(services, request, Permission::attendance);
        const auto name = decodePath(department);
        if (name.empty() || name.size() > 120) throw ApiError::validation({{"name", "must be between 1 and 120 characters"}});
        return jsonResponse(200, services.office.handleDepartment(name));
    });
    CROW_ROUTE(app, "/api/v1/activity").methods(HTTPMethod::Get)([&services](const crow::request& request) {
        require(services, request, Permission::read);
        return jsonResponse(200, services.office.listActivity(queryPage(request)));
    });

    CROW_CATCHALL_ROUTE(app)([](crow::response& response) {
        const ApiError error = response.code == 405
            ? ApiError(405, "method_not_allowed", "The route exists but does not support that method")
            : ApiError(404, "route_not_found", "The route does not exist");
        response = jsonResponse(error.status(), error.toJson());
    });
}
