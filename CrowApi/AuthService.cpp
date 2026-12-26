#include "AuthService.h"

#include <cctype>
#include <unordered_map>
#include <unordered_set>
#include <variant>

#include "BodyReader.h"
#include "Crypto.h"
#include "DateTime.h"

namespace
{
    constexpr int kAccessSeconds = 15 * 60;
    constexpr int kRefreshSeconds = 8 * 60 * 60;
    constexpr int kIdleSeconds = 30 * 60;
    constexpr int kChallengeSeconds = 5 * 60;
    constexpr int kResetSeconds = 30 * 60;
    constexpr int kLockSeconds = 15 * 60;
    constexpr int kMaxFailures = 5;

    const std::string kUser = R"sql(
        SELECT id, username, role, active, must_change_password, mfa_enabled, created_at
        FROM users)sql";

    const std::unordered_map<std::string, std::unordered_set<Permission>> kRoles = {
        {"viewer", {Permission::read}},
        {"inspector", {Permission::read, Permission::quality}},
        {"operator", {Permission::read, Permission::attendance, Permission::stock}},
        {"manager", {Permission::read, Permission::attendance, Permission::stock, Permission::quality, Permission::catalog}},
        {"admin", {Permission::read, Permission::attendance, Permission::stock, Permission::quality,
                   Permission::catalog, Permission::remove, Permission::admin}},
    };

    std::string passwordOf(BodyReader& reader, const std::string& field)
    {
        const auto value = reader.text(field, 128);
        if (value.size() < 12) reader.addError(field, "must be at least 12 characters");
        return value;
    }

    std::string usernameOf(BodyReader& reader)
    {
        auto username = reader.text("username", 64);
        if (username.size() < 3) reader.addError("username", "must be at least 3 characters");
        for (unsigned char ch : username)
        {
            if (!std::isalnum(ch) && ch != '.' && ch != '_' && ch != '-')
            {
                reader.addError("username", "may contain only letters, digits, '.', '_' and '-'");
                break;
            }
        }
        return username;
    }
}

bool allows(const std::string& role, Permission permission)
{
    const auto found = kRoles.find(role);
    return found != kRoles.end() && found->second.contains(permission);
}

AuthService::AuthService(Database& database, std::vector<unsigned char> dataKey)
    : database_(database), dataKey_(std::move(dataKey))
{
}

bool AuthService::hasUsers()
{
    return database_.read([](SQLite::Database& db) {
        return db.execAndGet("SELECT COUNT(*) FROM users").getInt() > 0;
    });
}

void AuthService::bootstrap(const std::string& username, const std::string& password)
{
    if (username.size() < 3 || password.size() < 12)
    {
        throw std::invalid_argument("CROWAPI_BOOTSTRAP_USERNAME and CROWAPI_BOOTSTRAP_PASSWORD must create a valid admin");
    }
    const auto hash = crypto::hashPassword(password);
    database_.write([&](SQLite::Database& db) {
        if (db.execAndGet("SELECT COUNT(*) FROM users").getInt() > 0) return;
        sql::insert(db, R"sql(
            INSERT INTO users (username, password_hash, role, active, must_change_password, mfa_enabled,
                               failed_logins, locked_until, created_at)
            VALUES (?, ?, 'admin', 1, 1, 0, 0, 0, ?))sql",
            {username, hash, nowIso()});
    });
}

Json AuthService::publicUser(const Json& user) const
{
    return {{"id", user["id"]}, {"username", user["username"]}, {"role", user["role"]},
            {"active", user["active"]}, {"must_change_password", user["must_change_password"]},
            {"mfa_enabled", user["mfa_enabled"]}, {"created_at", user["created_at"]}};
}

Json AuthService::issueSession(SQLite::Database& db, const Json& user)
{
    const auto access = crypto::randomToken();
    const auto refresh = crypto::randomToken();
    const auto now = unixNow();
    const auto id = sql::insert(db, R"sql(
        INSERT INTO sessions (user_id, access_hash, refresh_hash, access_expires, refresh_expires, last_seen, revoked, created_at)
        VALUES (?, ?, ?, ?, ?, ?, 0, ?))sql",
        {user["id"].get<std::int64_t>(), crypto::sha256Hex(access), crypto::sha256Hex(refresh),
         now + kAccessSeconds, now + kRefreshSeconds, now, nowIso()});
    sql::execute(db, "UPDATE users SET failed_logins = 0, locked_until = 0 WHERE id = ?",
                 {user["id"].get<std::int64_t>()});
    return {{"token_type", "Bearer"}, {"access_token", access}, {"expires_in", kAccessSeconds},
            {"refresh_token", refresh}, {"refresh_expires_in", kRefreshSeconds}, {"session_id", id},
            {"user", publicUser(user)}};
}

Json AuthService::login(const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"username", "password"});
    const auto username = reader.text("username", 64);
    const auto password = reader.text("password", 128);
    reader.throwIfInvalid();

    // The same message is returned for an unknown user and a wrong password.
    const ApiError denied(401, "invalid_credentials", "The username or password is not correct");

    auto outcome = database_.write([&](SQLite::Database& db) -> std::variant<Json, ApiError> {
        sql::Filter filter;
        filter.add("username = ? COLLATE NOCASE", username);
        auto user = sql::findOne(db, "SELECT id, username, role, active, must_change_password, mfa_enabled, created_at, password_hash, failed_logins, locked_until FROM users", filter);
        const auto now = unixNow();
        if (!user || !(*user)["active"].get<bool>())
        {
            auditOn(db, std::nullopt, "login_failed", username, ip);
            return denied;
        }
        if ((*user)["locked_until"].get<std::int64_t>() > now)
        {
            auditOn(db, (*user)["id"].get<std::int64_t>(), "login_locked", "", ip);
            return ApiError(429, "account_locked", "Too many failed sign-in attempts. Try again later");
        }
        if (!crypto::verifyPassword(password, (*user)["password_hash"].get<std::string>()))
        {
            const auto failures = (*user)["failed_logins"].get<std::int64_t>() + 1;
            const auto locked = failures >= kMaxFailures ? now + kLockSeconds : 0;
            sql::execute(db, "UPDATE users SET failed_logins = ?, locked_until = ? WHERE id = ?",
                         {failures, locked, (*user)["id"].get<std::int64_t>()});
            auditOn(db, (*user)["id"].get<std::int64_t>(), "login_failed", "", ip);
            return denied;
        }
        if ((*user)["mfa_enabled"].get<bool>())
        {
            const auto challenge = crypto::randomToken();
            sql::execute(db, "INSERT INTO mfa_challenges (token_hash, user_id, expires) VALUES (?, ?, ?)",
                         {crypto::sha256Hex(challenge), (*user)["id"].get<std::int64_t>(), now + kChallengeSeconds});
            auditOn(db, (*user)["id"].get<std::int64_t>(), "login_mfa_required", "", ip);
            return Json{{"mfa_required", true}, {"mfa_token", challenge}, {"expires_in", kChallengeSeconds}};
        }
        auditOn(db, (*user)["id"].get<std::int64_t>(), "login", "", ip);
        return issueSession(db, *user);
    });
    if (const auto* error = std::get_if<ApiError>(&outcome)) throw *error;
    return std::get<Json>(std::move(outcome));
}

Json AuthService::completeMfa(const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"mfa_token", "code", "recovery_code"});
    const auto token = reader.text("mfa_token", 128);
    const auto code = reader.optionalText("code", 16);
    const auto recovery = reader.optionalText("recovery_code", 64);
    if (!code && !recovery) reader.addError("code", "is required");
    reader.throwIfInvalid();

    auto outcome = database_.write([&](SQLite::Database& db) -> std::variant<Json, ApiError> {
        sql::Filter filter;
        filter.add("token_hash = ?", crypto::sha256Hex(token));
        auto challenge = sql::findOne(db, "SELECT token_hash, user_id, expires FROM mfa_challenges", filter);
        const auto now = unixNow();
        if (!challenge || (*challenge)["expires"].get<std::int64_t>() < now)
        {
            return ApiError(401, "invalid_mfa", "The verification code is not correct");
        }
        const auto userId = (*challenge)["user_id"].get<std::int64_t>();
        sql::Filter userFilter;
        userFilter.add("id = ?", userId);
        auto user = sql::findOne(db, "SELECT id, username, role, active, must_change_password, mfa_enabled, created_at, mfa_secret FROM users", userFilter);
        bool ok = false;
        if (code && user && !(*user)["mfa_secret"].is_null())
        {
            ok = crypto::verifyTotp(crypto::open((*user)["mfa_secret"].get<std::string>(), dataKey_), *code, now);
        }
        if (!ok && recovery)
        {
            sql::Filter codeFilter;
            codeFilter.add("user_id = ?", userId);
            codeFilter.add("code_hash = ?", crypto::sha256Hex(*recovery));
            codeFilter.add("used = 0");
            if (sql::findOne(db, "SELECT id, user_id, code_hash, used FROM recovery_codes", codeFilter))
            {
                sql::execute(db, "UPDATE recovery_codes SET used = 1 WHERE user_id = ? AND code_hash = ?",
                             {userId, crypto::sha256Hex(*recovery)});
                ok = true;
            }
        }
        sql::execute(db, "DELETE FROM mfa_challenges WHERE token_hash = ?", {crypto::sha256Hex(token)});
        if (!ok || !user || !(*user)["active"].get<bool>())
        {
            auditOn(db, userId, "mfa_failed", "", ip);
            return std::variant<Json, ApiError>(ApiError(401, "invalid_mfa", "The verification code is not correct"));
        }
        auditOn(db, userId, "login", "mfa", ip);
        return std::variant<Json, ApiError>(issueSession(db, *user));
    });
    if (const auto* error = std::get_if<ApiError>(&outcome)) throw *error;
    return std::get<Json>(std::move(outcome));
}

Json AuthService::refresh(const Json& body)
{
    BodyReader reader(body);
    reader.rejectUnknown({"refresh_token"});
    const auto token = reader.text("refresh_token", 128);
    reader.throwIfInvalid();
    const auto hash = crypto::sha256Hex(token);

    bool reused = false;
    auto refreshed = database_.write([&](SQLite::Database& db) {
        sql::Filter filter;
        filter.add("refresh_hash = ? OR previous_refresh = ?", hash);
        // findOne binds one value per '?'. The OR needs the hash twice.
        SQLite::Statement query(db, "SELECT id, user_id, refresh_hash, previous_refresh, refresh_expires, last_seen, revoked FROM sessions WHERE refresh_hash = ? OR previous_refresh = ?");
        query.bind(1, hash);
        query.bind(2, hash);
        if (!query.executeStep()) throw ApiError(401, "invalid_token", "The refresh token is not valid");
        const auto sessionId = query.getColumn(0).getInt64();
        const auto userId = query.getColumn(1).getInt64();
        const std::string current = query.getColumn(2).getString();
        const auto expires = query.getColumn(4).getInt64();
        const auto lastSeen = query.getColumn(5).getInt64();
        const bool revoked = query.getColumn(6).getInt() != 0;
        const auto now = unixNow();
        if (revoked || expires < now || lastSeen + kIdleSeconds < now)
        {
            throw ApiError(401, "invalid_token", "The refresh token is not valid");
        }
        if (current != hash)
        {
            // A rotated token was presented again. Revoke the session and keep that revocation.
            sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE id = ?", {sessionId});
            auditOn(db, userId, "refresh_reuse", "", "");
            reused = true;
            return Json();
        }
        sql::Filter userFilter;
        userFilter.add("id = ?", userId);
        auto user = sql::findOne(db, kUser, userFilter);
        if (!user || !(*user)["active"].get<bool>()) throw ApiError(401, "invalid_token", "The refresh token is not valid");

        const auto access = crypto::randomToken();
        const auto refreshToken = crypto::randomToken();
        sql::execute(db, R"sql(
            UPDATE sessions SET access_hash = ?, previous_refresh = refresh_hash, refresh_hash = ?,
                                access_expires = ?, refresh_expires = ?, last_seen = ?
            WHERE id = ?)sql",
            {crypto::sha256Hex(access), crypto::sha256Hex(refreshToken), now + kAccessSeconds, now + kRefreshSeconds, now, sessionId});
        return Json{{"token_type", "Bearer"}, {"access_token", access}, {"expires_in", kAccessSeconds},
                    {"refresh_token", refreshToken}, {"refresh_expires_in", kRefreshSeconds},
                    {"session_id", sessionId}, {"user", publicUser(*user)}};
    });
    if (reused) throw ApiError(401, "invalid_token", "The refresh token is not valid");
    return refreshed;
}

void AuthService::logout(const Principal& principal, const std::string& ip)
{
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE id = ?", {principal.sessionId});
    });
    audit(principal.userId, "logout", "", ip);
}

void AuthService::logoutAll(const Principal& principal, const std::string& ip)
{
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE user_id = ?", {principal.userId});
    });
    audit(principal.userId, "logout_all", "", ip);
}

Json AuthService::me(const Principal& principal)
{
    return database_.read([&](SQLite::Database& db) {
        return publicUser(sql::getById(db, kUser, "user", principal.userId));
    });
}

void AuthService::requirePassword(const Principal& principal, const std::string& password)
{
    const auto hash = database_.read([&](SQLite::Database& db) {
        SQLite::Statement query(db, "SELECT password_hash FROM users WHERE id = ?");
        query.bind(1, principal.userId);
        if (!query.executeStep()) throw ApiError(401, "unauthenticated", "Authentication is required");
        return query.getColumn(0).getString();
    });
    if (!crypto::verifyPassword(password, hash))
    {
        throw ApiError(401, "invalid_credentials", "The username or password is not correct");
    }
}

Json AuthService::changePassword(const Principal& principal, const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"current_password", "new_password"});
    const auto current = reader.text("current_password", 128);
    const auto next = passwordOf(reader, "new_password");
    reader.throwIfInvalid();
    requirePassword(principal, current);
    if (current == next) throw ApiError::validation({{"new_password", "must be different from the current password"}});
    const auto hash = crypto::hashPassword(next);
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE users SET password_hash = ?, must_change_password = 0 WHERE id = ?", {hash, principal.userId});
        sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE user_id = ? AND id <> ?", {principal.userId, principal.sessionId});
    });
    audit(principal.userId, "password_changed", "", ip);
    return me(principal);
}

Json AuthService::listSessions(const Principal& principal)
{
    return database_.read([&](SQLite::Database& db) {
        sql::Filter filter;
        filter.add("user_id = ?", principal.userId);
        filter.add("revoked = 0");
        return Json{{"data", sql::listAll(db,
            "SELECT id, user_id, created_at, last_seen, revoked FROM sessions", filter, "id")}};
    });
}

void AuthService::revokeSession(const Principal& principal, std::int64_t sessionId, const std::string& ip)
{
    database_.write([&](SQLite::Database& db) {
        if (sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE id = ? AND user_id = ?", {sessionId, principal.userId}) == 0)
        {
            throw ApiError::notFound("session", sessionId);
        }
    });
    audit(principal.userId, "session_revoked", std::to_string(sessionId), ip);
}

Json AuthService::beginMfa(const Principal& principal)
{
    const auto secret = crypto::randomBase32Secret();
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE users SET mfa_secret = ?, mfa_enabled = 0 WHERE id = ?",
                     {crypto::seal(secret, dataKey_), principal.userId});
    });
    return {{"secret", secret}, {"otpauth_url", "otpauth://totp/CrowApi:" + principal.username + "?secret=" + secret + "&issuer=CrowApi"}};
}

std::vector<std::string> AuthService::replaceRecoveryCodes(SQLite::Database& db, std::int64_t userId)
{
    sql::execute(db, "DELETE FROM recovery_codes WHERE user_id = ?", {userId});
    std::vector<std::string> codes;
    for (int i = 0; i < 10; ++i)
    {
        auto code = crypto::randomToken().substr(0, 10);
        codes.push_back(code);
        sql::insert(db, "INSERT INTO recovery_codes (user_id, code_hash, used) VALUES (?, ?, 0)",
                    {userId, crypto::sha256Hex(code)});
    }
    return codes;
}

Json AuthService::confirmMfa(const Principal& principal, const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"code"});
    const auto code = reader.text("code", 16);
    reader.throwIfInvalid();
    return database_.write([&](SQLite::Database& db) {
        SQLite::Statement query(db, "SELECT mfa_secret FROM users WHERE id = ?");
        query.bind(1, principal.userId);
        if (!query.executeStep() || query.getColumn(0).isNull()) throw ApiError(409, "mfa_not_started", "Start MFA setup first");
        const auto secret = crypto::open(query.getColumn(0).getString(), dataKey_);
        if (!crypto::verifyTotp(secret, code, unixNow())) throw ApiError(401, "invalid_mfa", "The verification code is not correct");
        sql::execute(db, "UPDATE users SET mfa_enabled = 1 WHERE id = ?", {principal.userId});
        sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE user_id = ? AND id <> ?", {principal.userId, principal.sessionId});
        Json codes = Json::array();
        for (const auto& item : replaceRecoveryCodes(db, principal.userId)) codes.push_back(item);
        auditOn(db, principal.userId, "mfa_enabled", "", ip);
        return Json{{"mfa_enabled", true}, {"recovery_codes", codes}};
    });
}

void AuthService::disableMfa(const Principal& principal, const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"password"});
    const auto password = reader.text("password", 128);
    reader.throwIfInvalid();
    requirePassword(principal, password);
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, "UPDATE users SET mfa_enabled = 0, mfa_secret = NULL WHERE id = ?", {principal.userId});
        sql::execute(db, "DELETE FROM recovery_codes WHERE user_id = ?", {principal.userId});
    });
    audit(principal.userId, "mfa_disabled", "", ip);
}

Json AuthService::newRecoveryCodes(const Principal& principal, const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"password"});
    const auto password = reader.text("password", 128);
    reader.throwIfInvalid();
    requirePassword(principal, password);
    return database_.write([&](SQLite::Database& db) {
        Json codes = Json::array();
        for (const auto& item : replaceRecoveryCodes(db, principal.userId)) codes.push_back(item);
        auditOn(db, principal.userId, "recovery_codes_rotated", "", ip);
        return Json{{"recovery_codes", codes}};
    });
}

void AuthService::completeReset(const Json& body, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"reset_token", "new_password"});
    const auto token = reader.text("reset_token", 128);
    const auto password = passwordOf(reader, "new_password");
    reader.throwIfInvalid();
    const auto hash = crypto::sha256Hex(token);
    const auto passwordHash = crypto::hashPassword(password);
    database_.write([&](SQLite::Database& db) {
        SQLite::Statement query(db, "SELECT user_id, expires, used FROM password_resets WHERE token_hash = ?");
        query.bind(1, hash);
        if (!query.executeStep() || query.getColumn(2).getInt() != 0 || query.getColumn(1).getInt64() < unixNow())
        {
            throw ApiError(401, "invalid_token", "The reset token is not valid");
        }
        const auto userId = query.getColumn(0).getInt64();
        sql::execute(db, "UPDATE password_resets SET used = 1 WHERE token_hash = ?", {hash});
        sql::execute(db, "UPDATE users SET password_hash = ?, must_change_password = 0, failed_logins = 0, locked_until = 0 WHERE id = ?",
                     {passwordHash, userId});
        sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE user_id = ?", {userId});
        auditOn(db, userId, "password_reset", "", ip);
    });
}

Principal AuthService::authenticate(const std::string& bearer)
{
    if (bearer.size() < 8 || bearer.substr(0, 7) != "Bearer ")
    {
        throw ApiError(401, "unauthenticated", "Authentication is required");
    }
    const auto hash = crypto::sha256Hex(bearer.substr(7));
    return database_.write([&](SQLite::Database& db) {
        SQLite::Statement query(db, R"sql(
            SELECT s.id, s.user_id, s.access_expires, s.last_seen, s.revoked, u.username, u.role, u.active, u.must_change_password
            FROM sessions s JOIN users u ON u.id = s.user_id
            WHERE s.access_hash = ?)sql");
        query.bind(1, hash);
        const auto now = unixNow();
        if (!query.executeStep() || query.getColumn(4).getInt() != 0 || query.getColumn(7).getInt() == 0
            || query.getColumn(2).getInt64() < now || query.getColumn(3).getInt64() + kIdleSeconds < now)
        {
            throw ApiError(401, "unauthenticated", "Authentication is required");
        }
        sql::execute(db, "UPDATE sessions SET last_seen = ? WHERE id = ?", {now, query.getColumn(0).getInt64()});
        Principal principal;
        principal.sessionId = query.getColumn(0).getInt64();
        principal.userId = query.getColumn(1).getInt64();
        principal.username = query.getColumn(5).getString();
        principal.role = query.getColumn(6).getString();
        principal.mustChangePassword = query.getColumn(8).getInt() != 0;
        return principal;
    });
}

Json AuthService::listUsers(const sql::Page& page)
{
    return database_.read([&](SQLite::Database& db) { return sql::listPage(db, kUser, {}, "id", page); });
}

Json AuthService::createUser(const Json& body, const Principal& actor, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"username", "password", "role"});
    const auto username = usernameOf(reader);
    const auto password = passwordOf(reader, "password");
    const auto role = reader.oneOf("role", {"admin", "manager", "operator", "inspector", "viewer"});
    reader.throwIfInvalid();
    const auto hash = crypto::hashPassword(password);
    auto created = database_.write([&](SQLite::Database& db) {
        const auto id = sql::insert(db, R"sql(
            INSERT INTO users (username, password_hash, role, active, must_change_password, mfa_enabled,
                               failed_logins, locked_until, created_at)
            VALUES (?, ?, ?, 1, 1, 0, 0, 0, ?))sql",
            {username, hash, role, nowIso()});
        return publicUser(sql::getById(db, kUser, "user", id));
    });
    audit(actor.userId, "user_created", username, ip);
    return created;
}

Json AuthService::updateUser(std::int64_t id, const Json& body, const Principal& actor, const std::string& ip)
{
    BodyReader reader(body);
    reader.rejectUnknown({"role", "active"});
    const auto role = reader.oneOf("role", {"admin", "manager", "operator", "inspector", "viewer"});
    const auto active = reader.boolean("active");
    reader.throwIfInvalid();
    auto updated = database_.write([&](SQLite::Database& db) {
        sql::getById(db, kUser, "user", id);
        if (id == actor.userId && !active) throw ApiError::conflict("cannot_disable_self", "You cannot deactivate your own account");
        sql::execute(db, "UPDATE users SET role = ?, active = ? WHERE id = ?", {role, static_cast<std::int64_t>(active), id});
        if (!active) sql::execute(db, "UPDATE sessions SET revoked = 1 WHERE user_id = ?", {id});
        return publicUser(sql::getById(db, kUser, "user", id));
    });
    audit(actor.userId, "user_updated", std::to_string(id), ip);
    return updated;
}

Json AuthService::issueReset(std::int64_t id, const Principal& actor, const std::string& ip)
{
    const auto token = crypto::randomToken();
    database_.write([&](SQLite::Database& db) {
        sql::getById(db, kUser, "user", id);
        sql::execute(db, "DELETE FROM password_resets WHERE user_id = ?", {id});
        sql::execute(db, "INSERT INTO password_resets (token_hash, user_id, expires, used) VALUES (?, ?, ?, 0)",
                     {crypto::sha256Hex(token), id, unixNow() + kResetSeconds});
    });
    audit(actor.userId, "password_reset_issued", std::to_string(id), ip);
    return {{"reset_token", token}, {"expires_in", kResetSeconds}};
}

Json AuthService::listAudit(const sql::Page& page)
{
    return database_.read([&](SQLite::Database& db) {
        return sql::listPage(db, "SELECT id, user_id, action, detail, ip, created_at FROM audit_events", {}, "id DESC", page);
    });
}

void AuthService::auditOn(SQLite::Database& db, std::optional<std::int64_t> userId, const std::string& action,
                          const std::string& detail, const std::string& ip)
{
    sql::insert(db, "INSERT INTO audit_events (user_id, action, detail, ip, created_at) VALUES (?, ?, ?, ?, ?)",
                {sql::orNull(userId), action, detail, ip, nowIso()});
}

void AuthService::audit(std::optional<std::int64_t> userId, const std::string& action, const std::string& detail, const std::string& ip)
{
    database_.write([&](SQLite::Database& db) { auditOn(db, userId, action, detail, ip); });
}

std::optional<Json> AuthService::replay(const Principal& principal, const std::string& key, const std::string&,
                                        const std::string&, const std::string& requestHash, int& status)
{
    return database_.read([&](SQLite::Database& db) -> std::optional<Json> {
        SQLite::Statement query(db, "SELECT request_hash, status, body FROM idempotency_keys WHERE user_id = ? AND key = ?");
        query.bind(1, principal.userId);
        query.bind(2, key);
        if (!query.executeStep()) return std::nullopt;
        if (query.getColumn(0).getString() != requestHash)
        {
            throw ApiError::conflict("idempotency_conflict", "This Idempotency-Key was already used with a different request");
        }
        status = query.getColumn(1).getInt();
        return Json::parse(query.getColumn(2).getString());
    });
}

void AuthService::remember(const Principal& principal, const std::string& key, const std::string& method, const std::string& path,
                           const std::string& requestHash, int status, const std::string& body)
{
    database_.write([&](SQLite::Database& db) {
        sql::execute(db, R"sql(
            INSERT OR IGNORE INTO idempotency_keys (user_id, key, method, path, request_hash, status, body, created)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?))sql",
            {principal.userId, key, method, path, requestHash, static_cast<std::int64_t>(status), body, unixNow()});
    });
}
