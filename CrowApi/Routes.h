#pragma once

#include <string>
#include <vector>

#include <crow.h>

#include "AuthService.h"
#include "InventoryService.h"
#include "OfficeFlow.h"
#include "ReportService.h"
#include "StaffService.h"

struct SecurityHeaders
{
    struct context
    {
    };

    std::vector<std::string> origins;
    int authLimit = 20;
    int apiLimit = 300;
    std::uint64_t maxBodyBytes = 64 * 1024;

    void before_handle(crow::request& request, crow::response& response, context&);
    void after_handle(crow::request& request, crow::response& response, context&);
};

using App = crow::App<SecurityHeaders>;

struct Services
{
    Services(Database& database, AuthService& authService)
        : staff(database), inventory(database), reports(database), office(database), auth(authService)
    {
    }

    StaffService staff;
    InventoryService inventory;
    ReportService reports;
    OfficeFlow office;
    AuthService& auth;
};

// The services must outlive the app.
void registerRoutes(App& app, Services& services);
