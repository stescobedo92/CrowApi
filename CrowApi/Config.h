#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

struct Config
{
    std::uint16_t port = 8080;
    std::uint16_t swaggerPort = 8081;
    std::string swaggerHost = "127.0.0.1";
    bool openBrowser = true;
    std::string databasePath = "data/crowapi.db";
    std::string publicUrl = "http://localhost:8080";
    std::string corsOrigin = "*";

    using Lookup = std::function<std::optional<std::string>(const char*)>;

    // Throws std::invalid_argument when a variable has an unusable value.
    static Config load(const Lookup& lookup);
    static Config fromEnvironment();
};
