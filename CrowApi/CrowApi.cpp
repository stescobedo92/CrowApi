#include <chrono>
#include <exception>
#include <future>
#include <iostream>

#include <swaggercpp/ui.hpp>

#include "ApiDocs.h"
#include "AuthService.h"
#include "Config.h"
#include "Crypto.h"
#include "Database.h"
#include "Routes.h"

namespace
{
    int run()
    {
        crypto::init();
        const Config config = Config::fromEnvironment();

        Database database(config.databasePath);
        const auto keyPath = config.databasePath == ":memory:" ? std::string() : config.databasePath + ".key";
        AuthService auth(database, keyPath.empty() ? crypto::loadOrCreateKey("crowapi.key") : crypto::loadOrCreateKey(keyPath));
        if (!auth.hasUsers())
        {
            if (config.bootstrapUsername.empty() || config.bootstrapPassword.empty())
            {
                throw std::runtime_error("No users exist. Set CROWAPI_BOOTSTRAP_USERNAME and CROWAPI_BOOTSTRAP_PASSWORD");
            }
            auth.bootstrap(config.bootstrapUsername, config.bootstrapPassword);
        }

        Services services(database, auth);

        App app;
        auto& security = app.get_middleware<SecurityHeaders>();
        security.maxBodyBytes = config.maxBodyBytes;
        security.origins = config.corsOrigins;
        registerRoutes(app, services);

        auto server = app.bindaddr(config.bindAddress).port(config.port).multithreaded().run_async();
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

        const auto docs = swaggercpp::SwaggerUiServer::start(buildApiDocument(config.publicUrl), options);
        for (const auto& issue : docs.issues()) std::cerr << "Swagger: " << issue.message << '\n';

        std::cout << "API:     " << config.publicUrl << '\n';
        if (docs) std::cout << "Swagger: " << docs.value().ui_url() << '\n';
        std::cout << std::flush;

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
