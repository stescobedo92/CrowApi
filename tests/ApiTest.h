#pragma once

#include <chrono>
#include <cstdint>
#include <format>
#include <string>

#include <gtest/gtest.h>

#include "AuthService.h"
#include "Crypto.h"
#include "Database.h"
#include "DateTime.h"
#include "Routes.h"

struct Reply
{
    int status;
    Json body;
    std::string location;

    std::string errorCode() const { return body.at("error").at("code").get<std::string>(); }

    // The field named by the only validation error.
    std::string invalidField() const
    {
        const auto& details = body.at("error").at("details");
        EXPECT_EQ(details.size(), 1u) << body.dump();
        return details.at(0).at("field").get<std::string>();
    }
};

// Sends requests through the real routes, without opening a port, to an API
// backed by its own in-memory database.
class ApiTest : public ::testing::Test
{
protected:
    ApiTest() : database(":memory:"), auth(database, std::vector<unsigned char>(32, 7)), services(database, auth)
    {
        crypto::init();
        auth.bootstrap("admin", "correct horse battery");
        const auto login = auth.login({{"username", "admin"}, {"password", "correct horse battery"}}, "test");
        // Bootstrap requires a password change. Tests use the account after that change.
        const auto principal = auth.authenticate("Bearer " + login["access_token"].get<std::string>());
        auth.changePassword(principal, {{"current_password", "correct horse battery"}, {"new_password", "correct horse battery 2"}}, "test");
        const auto again = auth.login({{"username", "admin"}, {"password", "correct horse battery 2"}}, "test");
        token = "Bearer " + again["access_token"].get<std::string>();
        app.loglevel(crow::LogLevel::Critical);
        app.get_middleware<SecurityHeaders>().apiLimit = 100000;
        app.get_middleware<SecurityHeaders>().authLimit = 100000;
        registerRoutes(app, services);
        app.validate();
    }

    Reply send(crow::HTTPMethod method, const std::string& url, const std::string& body = "")
    {
        crow::request request;
        request.method = method;
        request.raw_url = url;
        request.url = url.substr(0, url.find('?'));
        request.url_params = crow::query_string(url);
        request.body = body;
        if (!token.empty()) request.add_header("Authorization", token);

        crow::response response;
        app.handle_full(request, response);
        return {response.code, response.body.empty() ? Json() : Json::parse(response.body),
                response.get_header_value("Location")};
    }

    Reply get(const std::string& url) { return send(crow::HTTPMethod::Get, url); }
    Reply post(const std::string& url) { return send(crow::HTTPMethod::Post, url); }
    Reply post(const std::string& url, const Json& body) { return send(crow::HTTPMethod::Post, url, body.dump()); }
    Reply put(const std::string& url, const Json& body) { return send(crow::HTTPMethod::Put, url, body.dump()); }
    Reply remove(const std::string& url) { return send(crow::HTTPMethod::Delete, url); }

    static std::string today() { return nowIso().substr(0, 10); }

    static std::string daysFromToday(int days)
    {
        const auto digits = today();
        const std::chrono::year_month_day date{
            std::chrono::year{std::stoi(digits.substr(0, 4))},
            std::chrono::month{static_cast<unsigned>(std::stoi(digits.substr(5, 2)))},
            std::chrono::day{static_cast<unsigned>(std::stoi(digits.substr(8, 2)))}};
        return std::format("{:%F}", std::chrono::sys_days{date} + std::chrono::days{days});
    }

    // Each of these creates a valid record and returns its id.

    std::int64_t newDepartment(const std::string& name = "Dairy")
    {
        return idOf(post("/api/v1/departments", {{"name", name}}));
    }

    std::int64_t newEmployee(std::int64_t department, const std::string& code = "EMP-001")
    {
        return idOf(post("/api/v1/employees", employee(department, code)));
    }

    std::int64_t newProduct(std::int64_t department, const std::string& sku = "YOG-1", double minStock = 50)
    {
        return idOf(post("/api/v1/products", product(department, sku, minStock)));
    }

    std::int64_t newBatch(std::int64_t productId, const std::string& lot = "L-1", double quantity = 100,
                          int expiresInDays = 30)
    {
        return idOf(post("/api/v1/batches", batch(productId, lot, quantity, expiresInDays)));
    }

    std::int64_t newApprovedBatch(std::int64_t productId, std::int64_t inspector, const std::string& lot = "L-1",
                                  double quantity = 100, int expiresInDays = 30)
    {
        const auto id = newBatch(productId, lot, quantity, expiresInDays);
        const auto check = post(path("/api/v1/batches/", id, "/quality-checks"), passingCheck(inspector));
        EXPECT_EQ(check.body.value("result", ""), "approved") << check.body.dump();
        return id;
    }

    static Json employee(std::int64_t department, const std::string& code)
    {
        return {{"department_id", department}, {"code", code}, {"full_name", "Ana Torres"}, {"position", "Inspector"}};
    }

    static Json product(std::int64_t department, const std::string& sku, double minStock = 50)
    {
        return {{"department_id", department}, {"sku", sku}, {"name", "Plain yogurt"}, {"category", "Yogurts"},
                {"unit", "kg"}, {"min_stock", minStock}, {"min_temperature_c", 2}, {"max_temperature_c", 6}};
    }

    static Json batch(std::int64_t productId, const std::string& lot, double quantity, int expiresInDays)
    {
        return {{"product_id", productId}, {"lot_code", lot}, {"quantity", quantity},
                {"production_date", daysFromToday(-60)}, {"expiration_date", daysFromToday(expiresInDays)}};
    }

    static Json passingCheck(std::int64_t inspector)
    {
        return {{"inspector_id", inspector}, {"temperature_c", 4}, {"packaging_ok", true}, {"label_ok", true}};
    }

    static std::string path(const std::string& before, std::int64_t id, const std::string& after = "")
    {
        return before + std::to_string(id) + after;
    }

    Database database;
    AuthService auth;
    Services services;
    App app;
    std::string token;

private:
    static std::int64_t idOf(const Reply& reply)
    {
        EXPECT_EQ(reply.status, 201) << reply.body.dump();
        return reply.body.value("id", std::int64_t{0});
    }
};
