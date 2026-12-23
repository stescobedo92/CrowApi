#pragma once

#include <crow.h>
#include <crow/middlewares/cors.h>

#include "InventoryService.h"
#include "OfficeFlow.h"
#include "ReportService.h"
#include "StaffService.h"

using App = crow::App<crow::CORSHandler>;

struct Services
{
    explicit Services(Database& database)
        : staff(database), inventory(database), reports(database), office(database)
    {
    }

    StaffService staff;
    InventoryService inventory;
    ReportService reports;
    OfficeFlow office;
};

// The services must outlive the app.
void registerRoutes(App& app, Services& services);
