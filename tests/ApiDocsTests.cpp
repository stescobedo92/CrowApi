#include <algorithm>
#include <cctype>

#include <swaggercpp/reader.hpp>
#include <swaggercpp/validator.hpp>
#include <swaggercpp/writer.hpp>

#include "ApiDocs.h"
#include "ApiTest.h"

namespace
{
    std::string describe(const std::vector<swaggercpp::Issue>& issues)
    {
        std::string text;
        for (const auto& issue : issues) text += issue.path + ": " + issue.message + "\n";
        return text;
    }

    std::string replaceAll(std::string text, const std::string& from, const std::string& to)
    {
        for (auto at = text.find(from); at != std::string::npos; at = text.find(from)) text.replace(at, from.size(), to);
        return text;
    }
}

TEST(ApiDocsTest, IsAValidOpenApiDocument)
{
    swaggercpp::ValidatorOptions options;
    options.require_operation_id = true;
    const auto document = buildApiDocument("http://localhost:8080");
    const auto report = swaggercpp::DocumentValidator(options).validate(document);
    EXPECT_TRUE(report.ok()) << describe(report.issues);

    const auto json = swaggercpp::DocumentWriter::write_json(document);
    ASSERT_TRUE(json) << describe(json.issues());
    const auto read = swaggercpp::DocumentReader::read(json.value());
    EXPECT_TRUE(read) << describe(read.issues());
    EXPECT_EQ(document.servers.front().url, "http://localhost:8080");
}

TEST(ApiDocsTest, EveryReferencedSchemaExists)
{
    const auto document = buildApiDocument("");
    const std::string json = swaggercpp::DocumentWriter::write_json(document).value();
    const std::string prefix = "#/components/schemas/";
    int references = 0;
    for (auto at = json.find(prefix); at != std::string::npos; at = json.find(prefix, at + 1))
    {
        const auto start = at + prefix.size();
        const auto name = json.substr(start, json.find('"', start) - start);
        EXPECT_TRUE(document.components.schemas.contains(name)) << name;
        ++references;
    }
    EXPECT_GT(references, 0);
}

using ApiDocsRoutesTest = ApiTest;

TEST_F(ApiDocsRoutesTest, EveryDocumentedOperationHasARoute)
{
    int operations = 0;
    for (const auto& [path, item] : buildApiDocument("").paths)
    {
        const auto url = replaceAll(replaceAll(path, "{id}", "1"), "{name}", "x");
        for (const auto& [method, operation] : item.operations)
        {
            std::string name(swaggercpp::to_string(method));
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

            crow::request request;
            request.method = crow::HTTPMethod::Options;
            request.url = request.raw_url = url;
            crow::response response;
            app.handle_full(request, response);
            EXPECT_NE((response.get_header_value("Allow") + ",").find(" " + name + ","), std::string::npos)
                << name << " " << path;
            ++operations;
        }
    }
    // The number of CROW_ROUTE entries in Routes.cpp: a new route has to be documented too.
    EXPECT_EQ(operations, 33);
}
