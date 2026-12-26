#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

struct Config
{
    std::uint16_t port = 8080;
    std::uint16_t swaggerPort = 8081;
    std::string bindAddress = "127.0.0.1";
    std::string swaggerHost = "127.0.0.1";
    bool openBrowser = true;
    std::string databasePath = "data/crowapi.db";
    std::string publicUrl = "http://localhost:8080";
    std::vector<std::string> corsOrigins{"http://127.0.0.1:8081", "http://localhost:8081"};
    std::string bootstrapUsername;
    std::string bootstrapPassword;
    std::uint64_t maxBodyBytes = 64 * 1024;

    using Lookup = std::function<std::optional<std::string>(const char*)>;

    // Throws std::invalid_argument when a variable has an unusable value.
    static Config load(const Lookup& lookup);
    static Config fromEnvironment();
};
