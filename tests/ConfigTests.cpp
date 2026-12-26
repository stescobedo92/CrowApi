#include <map>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>

#include "Config.h"

namespace
{
    Config load(const std::map<std::string, std::string>& variables)
    {
        return Config::load([&](const char* name) -> std::optional<std::string> {
            const auto found = variables.find(name);
            if (found == variables.end()) return std::nullopt;
            return found->second;
        });
    }
}

TEST(ConfigTest, HasDefaults)
{
    const auto config = load({});
    EXPECT_EQ(config.port, 8080);
    EXPECT_EQ(config.swaggerPort, 8081);
    EXPECT_EQ(config.swaggerHost, "127.0.0.1");
    EXPECT_TRUE(config.openBrowser);
    EXPECT_EQ(config.databasePath, "data/crowapi.db");
    EXPECT_EQ(config.publicUrl, "http://localhost:8080");
    EXPECT_EQ(config.bindAddress, "127.0.0.1");
    EXPECT_EQ(config.corsOrigins.front(), "http://127.0.0.1:8081");
}

TEST(ConfigTest, ReadsVariables)
{
    const auto config = load({{"CROWAPI_PORT", "9000"}, {"CROWAPI_SWAGGER_PORT", "9001"},
                              {"CROWAPI_OPEN_BROWSER", "false"}, {"CROWAPI_DB_PATH", "/data/x.db"}});
    EXPECT_EQ(config.port, 9000);
    EXPECT_EQ(config.swaggerPort, 9001);
    EXPECT_FALSE(config.openBrowser);
    EXPECT_EQ(config.databasePath, "/data/x.db");
    EXPECT_EQ(config.publicUrl, "http://localhost:9000");
}

TEST(ConfigTest, TreatsEmptyVariablesAsUnset)
{
    EXPECT_EQ(load({{"CROWAPI_PORT", ""}}).port, 8080);
}

TEST(ConfigTest, RejectsUnusableValues)
{
    for (const char* port : {"0", "65536", "80a", "-1"})
    {
        EXPECT_THROW(load({{"CROWAPI_PORT", port}}), std::invalid_argument) << port;
    }
    EXPECT_THROW(load({{"CROWAPI_OPEN_BROWSER", "maybe"}}), std::invalid_argument);
    EXPECT_THROW(load({{"CROWAPI_PORT", "8081"}}), std::invalid_argument);
    EXPECT_THROW(load({{"CROWAPI_CORS_ORIGIN", "*"}}), std::invalid_argument);
}
