#include "Config.h"

#include <charconv>
#include <cstdlib>
#include <stdexcept>

namespace
{
    std::uint16_t parsePort(const char* name, const std::string& text)
    {
        unsigned int value = 0;
        const char* end = text.data() + text.size();
        const auto [parsedUntil, error] = std::from_chars(text.data(), end, value);
        if (error != std::errc{} || parsedUntil != end || value < 1 || value > 65535)
        {
            throw std::invalid_argument(std::string(name) + " must be a port between 1 and 65535, not '" + text + "'");
        }
        return static_cast<std::uint16_t>(value);
    }

    bool parseBool(const char* name, const std::string& text)
    {
        if (text == "1" || text == "true") return true;
        if (text == "0" || text == "false") return false;
        throw std::invalid_argument(std::string(name) + " must be true or false, not '" + text + "'");
    }
}

Config Config::load(const Lookup& lookup)
{
    // An empty variable counts as unset, which is how compose passes undefined ones.
    const auto read = [&lookup](const char* name) -> std::optional<std::string> {
        auto value = lookup(name);
        if (value && value->empty()) return std::nullopt;
        return value;
    };

    Config config;
    if (const auto value = read("CROWAPI_PORT")) config.port = parsePort("CROWAPI_PORT", *value);
    if (const auto value = read("CROWAPI_SWAGGER_PORT")) config.swaggerPort = parsePort("CROWAPI_SWAGGER_PORT", *value);
    if (const auto value = read("CROWAPI_BIND")) config.bindAddress = *value;
    if (const auto value = read("CROWAPI_SWAGGER_HOST")) config.swaggerHost = *value;
    if (const auto value = read("CROWAPI_OPEN_BROWSER")) config.openBrowser = parseBool("CROWAPI_OPEN_BROWSER", *value);
    if (const auto value = read("CROWAPI_DB_PATH")) config.databasePath = *value;
    if (const auto value = read("CROWAPI_BOOTSTRAP_USERNAME")) config.bootstrapUsername = *value;
    if (const auto value = read("CROWAPI_BOOTSTRAP_PASSWORD")) config.bootstrapPassword = *value;
    if (const auto value = read("CROWAPI_CORS_ORIGIN"))
    {
        if (*value == "*") throw std::invalid_argument("CROWAPI_CORS_ORIGIN cannot be *");
        config.corsOrigins.clear();
        std::string current;
        for (char ch : *value + ",")
        {
            if (ch == ',')
            {
                if (!current.empty()) config.corsOrigins.push_back(current);
                current.clear();
            }
            else if (ch != ' ')
            {
                current.push_back(ch);
            }
        }
        if (config.corsOrigins.empty()) throw std::invalid_argument("CROWAPI_CORS_ORIGIN must list at least one origin");
    }
    else
    {
        config.corsOrigins = {
            "http://127.0.0.1:" + std::to_string(config.swaggerPort),
            "http://localhost:" + std::to_string(config.swaggerPort)};
    }

    config.publicUrl = read("CROWAPI_PUBLIC_URL").value_or("http://localhost:" + std::to_string(config.port));

    if (config.port == config.swaggerPort)
    {
        throw std::invalid_argument("CROWAPI_PORT and CROWAPI_SWAGGER_PORT must be different");
    }
    return config;
}

Config Config::fromEnvironment()
{
    return load([](const char* name) -> std::optional<std::string> {
        const char* value = std::getenv(name);
        if (value == nullptr) return std::nullopt;
        return std::string(value);
    });
}
