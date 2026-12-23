#include "ApiTest.h"

using HttpTest = ApiTest;

TEST_F(HttpTest, ReportsHealth)
{
    const auto reply = get("/health");
    EXPECT_EQ(reply.status, 200);
    EXPECT_EQ(reply.body["status"], "ok");
}

TEST_F(HttpTest, AnswersUnknownRoutesAndMethodsWithJson)
{
    EXPECT_EQ(get("/nothing").status, 404);
    EXPECT_EQ(get("/nothing").errorCode(), "route_not_found");
    EXPECT_EQ(remove("/api/v1/departments").status, 405);
    EXPECT_EQ(remove("/api/v1/departments").errorCode(), "method_not_allowed");
}

TEST_F(HttpTest, RejectsBodiesThatAreNotJsonObjects)
{
    EXPECT_EQ(send(crow::HTTPMethod::Post, "/api/v1/departments", "{\"name\":").errorCode(), "invalid_json");
    EXPECT_EQ(send(crow::HTTPMethod::Post, "/api/v1/departments", "").errorCode(), "invalid_json");
    EXPECT_EQ(send(crow::HTTPMethod::Post, "/api/v1/products", "{\"min_stock\":1e999}").errorCode(), "invalid_json");
    EXPECT_EQ(send(crow::HTTPMethod::Post, "/api/v1/departments", "[]").errorCode(), "validation_error");
}

TEST_F(HttpTest, TextLengthIsMeasuredInCharacters)
{
    std::string name;
    for (int i = 0; i < 120; ++i) name += "é";
    EXPECT_EQ(post("/api/v1/departments", {{"name", name}}).status, 201);
    EXPECT_EQ(post("/api/v1/departments", {{"name", name + "é"}}).invalidField(), "name");
}

TEST_F(HttpTest, TreatsSqlInTheInputAsText)
{
    const std::string name = "x'); DROP TABLE departments; --";
    ASSERT_EQ(post("/api/v1/departments", {{"name", name}}).status, 201);
    EXPECT_EQ(get("/api/v1/departments").body["data"][0]["name"], name);
}

TEST_F(HttpTest, PaginatesLists)
{
    for (const char* name : {"A", "B", "C"}) newDepartment(name);

    const auto page = get("/api/v1/departments?limit=2&offset=1").body;
    ASSERT_EQ(page["data"].size(), 2u);
    EXPECT_EQ(page["data"][0]["name"], "B");
    EXPECT_EQ(page["pagination"], (Json{{"limit", 2}, {"offset", 1}, {"total", 3}}));

    EXPECT_EQ(get("/api/v1/departments?limit=201").invalidField(), "limit");
    EXPECT_EQ(get("/api/v1/departments?limit=2x").invalidField(), "limit");
    EXPECT_EQ(get("/api/v1/departments?offset=-1").invalidField(), "offset");
}

TEST_F(HttpTest, TheOriginalEndpointsStillWork)
{
    const auto in = post("/input");
    EXPECT_EQ(in.status, 200);
    EXPECT_TRUE(in.body["message"].get<std::string>().starts_with("Entry registered at " + today() + " "));
    EXPECT_TRUE(post("/output").body["message"].get<std::string>().starts_with("Exit registered at "));
    EXPECT_TRUE(post("/department/Caf%C3%A9").body["message"].get<std::string>().starts_with(
        "Operation in department: Café registered at "));

    const auto activity = get("/api/v1/activity").body["data"];
    ASSERT_EQ(activity.size(), 3u);
    EXPECT_EQ(activity[0]["kind"], "department");
    EXPECT_EQ(activity[0]["department"], "Café");
    EXPECT_EQ(activity[2]["kind"], "input");
}

TEST_F(HttpTest, SurvivesMalformedPathEncoding)
{
    EXPECT_EQ(post("/department/%FF").status, 200);
    EXPECT_EQ(post("/department/100%").status, 200);
    EXPECT_EQ(get("/api/v1/activity").status, 200);
}
