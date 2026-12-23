#include <chrono>
#include <exception>
#include <future>
#include <iostream>

#include <swaggercpp/ui.hpp>

#include "ApiDocs.h"
#include "Config.h"
#include "Database.h"
#include "Routes.h"

namespace
{
    int run()
    {
        const Config config = Config::fromEnvironment();

        Database database(config.databasePath);
        Services services(database);

        App app;
        app.get_middleware<crow::CORSHandler>().global().origin(config.corsOrigin);
        registerRoutes(app, services);

        // Crow only logs a failed bind, so wait to know whether the port was free.
        auto server = app.port(config.port).multithreaded().run_async();
        while (!app.is_bound() && server.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready)
        {
        }
        if (!app.is_bound())
        {
            server.get();
            std::cerr << "Could not open port " << config.port << ". Set CROWAPI_PORT to use another one.\n";
            return 1;
        }

        swaggercpp::SwaggerUiOptions options;
        options.host = config.swaggerHost;
        options.port = config.swaggerPort;
        options.open_browser = config.openBrowser;
        options.title = "CrowApi";

        // The API is still useful without its documentation, so this is not fatal.
        const auto docs = swaggercpp::SwaggerUiServer::start(buildApiDocument(config.publicUrl), options);
        for (const auto& issue : docs.issues()) std::cerr << "Swagger: " << issue.message << '\n';

        std::cout << "API:     " << config.publicUrl << '\n';
        if (docs) std::cout << "Swagger: " << docs.value().ui_url() << '\n';
        std::cout << std::flush;

        // Returns after Ctrl+C or SIGTERM.
        server.get();
        return 0;
    }
}

int main()
{
    try
    {
        return run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "Could not start CrowApi: " << error.what() << '\n';
        return 1;
    }
}
