#include "ApiTest.h"
#include "Crypto.h"

using AuthTest = ApiTest;

namespace
{
    Reply anonymous(App& app, crow::HTTPMethod method, const std::string& url, const std::string& body = "")
    {
        crow::request request;
        request.method = method;
        request.raw_url = url;
        request.url = url;
        request.body = body;
        crow::response response;
        app.handle_full(request, response);
        return {response.code, response.body.empty() ? Json() : Json::parse(response.body),
                response.get_header_value("Location")};
    }
}

TEST_F(AuthTest, RejectsAnonymousReadsAndWrites)
{
    EXPECT_EQ(anonymous(app, crow::HTTPMethod::Get, "/api/v1/departments").status, 401);
    EXPECT_EQ(anonymous(app, crow::HTTPMethod::Post, "/api/v1/departments", R"({"name":"Dairy"})").errorCode(), "unauthenticated");
    EXPECT_EQ(get("/health").status, 200);
}

TEST_F(AuthTest, LoginDoesNotRevealWhetherTheUserExists)
{
    const auto missing = post("/api/v1/auth/login", {{"username", "nobody"}, {"password", "correct horse battery"}});
    const auto wrong = post("/api/v1/auth/login", {{"username", "admin"}, {"password", "wrong password"}});
    EXPECT_EQ(missing.status, 401);
    EXPECT_EQ(wrong.status, 401);
    EXPECT_EQ(missing.body, wrong.body);
}

TEST_F(AuthTest, LocksTheAccountAfterRepeatedFailures)
{
    for (int i = 0; i < 5; ++i)
    {
        post("/api/v1/auth/login", {{"username", "admin"}, {"password", "wrong password"}});
    }
    const auto locked = post("/api/v1/auth/login", {{"username", "admin"}, {"password", "correct horse battery 2"}});
    EXPECT_EQ(locked.status, 429);
    EXPECT_EQ(locked.errorCode(), "account_locked");
}

TEST_F(AuthTest, ViewerCannotChangeTheCatalog)
{
    ASSERT_EQ(post("/api/v1/users", {{"username", "viewer1"}, {"password", "viewer password"}, {"role", "viewer"}}).status, 201);
    const auto login = [&] {
        crow::request request;
        request.method = crow::HTTPMethod::Post;
        request.url = request.raw_url = "/api/v1/auth/login";
        request.body = Json{{"username", "viewer1"}, {"password", "viewer password"}}.dump();
        crow::response response;
        app.handle_full(request, response);
        return Json::parse(response.body);
    }();
    ASSERT_TRUE(login.contains("access_token")) << login.dump();
    auth.changePassword(auth.authenticate("Bearer " + login["access_token"].get<std::string>()),
                        {{"current_password", "viewer password"}, {"new_password", "viewer password 2"}}, "test");
    const auto ready = auth.login({{"username", "viewer1"}, {"password", "viewer password 2"}}, "test");

    crow::request request;
    request.method = crow::HTTPMethod::Post;
    request.url = request.raw_url = "/api/v1/departments";
    request.body = R"({"name":"Dairy"})";
    request.add_header("Authorization", "Bearer " + ready["access_token"].get<std::string>());
    crow::response response;
    app.handle_full(request, response);
    EXPECT_EQ(response.code, 403);
}

TEST_F(AuthTest, RefreshRotatesTheTokenAndDetectsReuse)
{
    const auto login = auth.login({{"username", "admin"}, {"password", "correct horse battery 2"}}, "test");
    const auto refreshed = auth.refresh({{"refresh_token", login["refresh_token"]}});
    EXPECT_NE(refreshed["refresh_token"], login["refresh_token"]);
    EXPECT_THROW(auth.refresh({{"refresh_token", login["refresh_token"]}}), ApiError);
    EXPECT_THROW(auth.authenticate("Bearer " + refreshed["access_token"].get<std::string>()), ApiError);
}

TEST_F(AuthTest, TotpAcceptsTheCurrentCode)
{
    const auto secret = crypto::randomBase32Secret();
    const auto code = crypto::totpCode(secret, unixNow());
    EXPECT_TRUE(crypto::verifyTotp(secret, code, unixNow()));
    EXPECT_FALSE(crypto::verifyTotp(secret, "000000", unixNow()));
}

TEST_F(AuthTest, RejectsUnknownFields)
{
    const auto reply = post("/api/v1/departments", {{"name", "Dairy"}, {"admin", true}});
    EXPECT_EQ(reply.status, 400);
    EXPECT_EQ(reply.invalidField(), "admin");
}

TEST_F(AuthTest, ReplaysAnIdempotentCreate)
{
    crow::request request;
    request.method = crow::HTTPMethod::Post;
    request.url = request.raw_url = "/api/v1/departments";
    request.body = R"({"name":"Dairy"})";
    request.add_header("Authorization", token);
    request.add_header("Idempotency-Key", "dept-1");
    crow::response first;
    app.handle_full(request, first);
    crow::response second;
    app.handle_full(request, second);
    EXPECT_EQ(first.code, 201);
    EXPECT_EQ(second.code, 201);
    EXPECT_EQ(first.body, second.body);
    EXPECT_EQ(get("/api/v1/departments").body["pagination"]["total"], 1);
}

TEST_F(AuthTest, LogoutRevokesTheAccessToken)
{
    ASSERT_EQ(post("/api/v1/auth/logout").status, 204);
    EXPECT_EQ(get("/api/v1/departments").status, 401);
}
