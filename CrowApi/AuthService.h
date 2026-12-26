#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Database.h"
#include "Sql.h"

struct Principal
{
    std::int64_t userId = 0;
    std::int64_t sessionId = 0;
    std::string username;
    std::string role;
    bool mustChangePassword = false;
};

enum class Permission
{
    read,
    attendance,
    stock,
    quality,
    catalog,
    remove,
    admin
};

bool allows(const std::string& role, Permission permission);

class AuthService
{
public:
    AuthService(Database& database, std::vector<unsigned char> dataKey);

    bool hasUsers();
    void bootstrap(const std::string& username, const std::string& password);

    Json login(const Json& body, const std::string& ip);
    Json completeMfa(const Json& body, const std::string& ip);
    Json refresh(const Json& body);
    void logout(const Principal& principal, const std::string& ip);
    void logoutAll(const Principal& principal, const std::string& ip);
    Json me(const Principal& principal);
    Json changePassword(const Principal& principal, const Json& body, const std::string& ip);

    Json listSessions(const Principal& principal);
    void revokeSession(const Principal& principal, std::int64_t sessionId, const std::string& ip);

    Json beginMfa(const Principal& principal);
    Json confirmMfa(const Principal& principal, const Json& body, const std::string& ip);
    void disableMfa(const Principal& principal, const Json& body, const std::string& ip);
    Json newRecoveryCodes(const Principal& principal, const Json& body, const std::string& ip);

    void completeReset(const Json& body, const std::string& ip);

    Principal authenticate(const std::string& bearer);

    Json listUsers(const sql::Page& page);
    Json createUser(const Json& body, const Principal& actor, const std::string& ip);
    Json updateUser(std::int64_t id, const Json& body, const Principal& actor, const std::string& ip);
    Json issueReset(std::int64_t id, const Principal& actor, const std::string& ip);
    Json listAudit(const sql::Page& page);

    void audit(std::optional<std::int64_t> userId, const std::string& action, const std::string& detail, const std::string& ip);
    void auditOn(SQLite::Database& db, std::optional<std::int64_t> userId, const std::string& action,
                 const std::string& detail, const std::string& ip);

    std::optional<Json> replay(const Principal& principal, const std::string& key, const std::string& method,
                               const std::string& path, const std::string& requestHash, int& status);
    void remember(const Principal& principal, const std::string& key, const std::string& method, const std::string& path,
                  const std::string& requestHash, int status, const std::string& body);

private:
    Json issueSession(SQLite::Database& db, const Json& user);
    Json publicUser(const Json& user) const;
    void requirePassword(const Principal& principal, const std::string& password);
    std::vector<std::string> replaceRecoveryCodes(SQLite::Database& db, std::int64_t userId);

    Database& database_;
    std::vector<unsigned char> dataKey_;
};
