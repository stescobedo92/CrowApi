# CrowApi user guide

CrowApi is an HTTP API. It has no application screens of its own. The screenshots in this guide show the real Swagger UI and real API responses from a local run with synthetic accounts.

## Contents

- [What it does](#what-it-does)
- [Requirements](#requirements)
- [Start the API](#start-the-api)
- [First admin account](#first-admin-account)
- [Sign in](#sign-in)
- [Change the temporary password](#change-the-temporary-password)
- [Roles](#roles)
- [Use the department API](#use-the-department-api)
- [Pagination, search, and sorting](#pagination-search-and-sorting)
- [MFA](#mfa)
- [Sessions and logout](#sessions-and-logout)
- [Password reset](#password-reset)
- [Errors](#errors)
- [Rate limits and retries](#rate-limits-and-retries)
- [Security notes](#security-notes)
- [Troubleshooting](#troubleshooting)

## What it does

The API keeps departments, employees, attendance, products, batches, stock movements, and quality checks for a food-company department. Every business route requires a signed-in account.

Base URL for a local run: `http://127.0.0.1:8080`

Swagger UI: `http://127.0.0.1:8081`

![Swagger UI showing the Authentication, Departments, and other API groups, with an Authorize button](images/01-swagger-overview.png)

Swagger UI lists every operation. Use **Authorize** after you have an access token. The token is a secret: do not paste it into tickets or screenshots.

## Requirements

- Windows with Visual Studio, or Linux with GCC 14
- CMake, Ninja, and vcpkg
- Or Docker

## Start the API

From a Visual Studio developer prompt:

```bat
cmake --preset x64-release
cmake --build --preset x64-release
set CROWAPI_BOOTSTRAP_USERNAME=docs-admin
set CROWAPI_BOOTSTRAP_PASSWORD=replace-this-password
out\build\x64-release\CrowApi\CrowApi.exe
```

The bootstrap password must be at least 12 characters. It is used only when the database has no users.

With Docker, set `CROWAPI_BOOTSTRAP_USERNAME` and `CROWAPI_BOOTSTRAP_PASSWORD` before `docker compose up --build -d`.

Expected result: the process prints the API URL and the Swagger URL.

## First admin account

On the first start, CrowApi creates one admin from the bootstrap variables. That account must change its password before it can call business routes.

There is no public registration and no email verification. This deployment has no mail server. An admin creates every other account.

## Sign in

Purpose: get an access token.

1. Send `POST /api/v1/auth/login` with `username` and `password`.
2. If the response contains `mfa_required`, send the `mfa_token` and a current code to `POST /api/v1/auth/mfa`.
3. Send the access token as `Authorization: Bearer <token>` on later requests.

```sh
curl -X POST http://127.0.0.1:8080/api/v1/auth/login \
  -H "Content-Type: application/json" \
  -d "{\"username\":\"docs-admin\",\"password\":\"replace-this-password\"}"
```

A wrong password returns `401` and the same message used for an unknown user.

![Swagger UI login response with status 200. The password and both tokens are redacted.](images/04-login-success-redacted.png)

The access token lasts 15 minutes. The refresh token lasts 8 hours and is rotated every time it is used. Using an old refresh token revokes that session.

A request without a token is rejected:

![Browser showing the JSON error unauthenticated for GET /api/v1/departments](images/02-anonymous-request-denied.png)

Checklist:

- Login returns `access_token` and `refresh_token`.
- `GET /api/v1/auth/me` with the token returns the username and role.
- The same request without the token returns `401`.

## Change the temporary password

Purpose: finish first sign-in.

1. Call `POST /api/v1/auth/password` with `current_password` and `new_password`.
2. The new password must be at least 12 characters and different from the current one.
3. Other sessions of that account are revoked.

Until this succeeds, business routes return `403` with code `password_change_required`.

## Roles

| Role | Can read | Attendance and quick log | Stock and batches | Quality checks | Catalog changes | Delete | Accounts and audit |
|---|---|---|---|---|---|---|---|
| viewer | Yes | No | No | No | No | No | No |
| inspector | Yes | No | No | Yes | No | No | No |
| operator | Yes | Yes | Yes | No | No | No | No |
| manager | Yes | Yes | Yes | Yes | Yes | No | No |
| admin | Yes | Yes | Yes | Yes | Yes | Yes | Yes |

The server enforces this. Hiding a button is not involved, because there is no application UI.

A viewer who tries to create a department receives `403`:

![Real responses: a viewer receives 403 forbidden, and an empty department name receives 400 validation_error](images/06-viewer-denied-and-validation-error.png)

## Use the department API

The business workflows are the same as before authentication was added: create a department, add employees, check them in, create products and batches, record quality checks, and move stock. The README still shows those request bodies.

An authorized list looks like this:

![Real response for GET /api/v1/departments with limit 10 and sort name. The bearer token is redacted.](images/05-authorized-department-list.png)

Send `Idempotency-Key` on POST requests that create a record or change stock. Repeating the same key and the same body returns the first response and does not apply the change twice.

## Pagination, search, and sorting

List routes accept:

- `limit` from 1 to 200, default 50
- `offset` from 0 to 100000
- `q` for a prefix search, on departments, employees, and products
- `sort` from an allowlist. A leading `-` means descending.

Department sort fields: `id`, `name`.
Employee sort fields: `id`, `full_name`, `code`.
Product sort fields: `id`, `name`, `sku`.

Reports use the same `limit` and `offset`.

## MFA

1. `POST /api/v1/auth/mfa/setup` returns a TOTP secret and an `otpauth_url`.
2. Add the secret to an authenticator app.
3. `POST /api/v1/auth/mfa/confirm` with the current 6-digit code.
4. Store the recovery codes. They are shown once and stored only as hashes.

To turn MFA off, send the current password to `POST /api/v1/auth/mfa/disable`.

## Sessions and logout

- `GET /api/v1/auth/sessions` lists your active sessions.
- `DELETE /api/v1/auth/sessions/{id}` revokes one of them.
- `POST /api/v1/auth/logout` revokes the current session.
- `POST /api/v1/auth/logout-all` revokes every session.

A session also ends after 30 minutes without a request.

## Password reset

There is no email. An admin calls `POST /api/v1/users/{id}/password-reset` and receives a one-time token, shown once. The user sends that token and a new password to `POST /api/v1/auth/password-reset`. The token expires after 30 minutes and can be used once. All sessions of that account are revoked.

## Errors

Errors keep this shape:

```json
{ "error": { "code": "validation_error", "message": "Some fields have invalid values", "details": [ { "field": "name", "message": "cannot be empty" } ] } }
```

| Status | Meaning |
|---|---|
| 400 | Invalid JSON, unknown field, or invalid value |
| 401 | Missing or invalid credentials or token |
| 403 | Signed in, but the role or password state does not allow the call |
| 404 | Record or route not found |
| 409 | Conflict, including a reused idempotency key with a different body |
| 413 | Body larger than 64 KiB |
| 429 | Too many requests, or the account is temporarily locked |

## Rate limits and retries

Each client address may send 20 authentication requests and 300 other requests per minute. After 5 failed sign-ins, that account is locked for 15 minutes.

Retry a create or stock POST only with the same `Idempotency-Key`.

## Security notes

- The API listens on `127.0.0.1` unless `CROWAPI_BIND` says otherwise.
- CORS allows only the configured origins. `*` is rejected.
- Put a TLS reverse proxy in front of the API before exposing it beyond this machine.
- The database file, the `.key` file beside it, and migration backups must not be committed or shared.
- Passwords are stored with Argon2id. Tokens are stored only as hashes.

## Troubleshooting

| What you see | What to do |
|---|---|
| The process exits asking for bootstrap variables | Set both bootstrap variables, or start against a database that already has a user |
| `password_change_required` | Change the temporary password |
| `account_locked` | Wait 15 minutes |
| `unauthenticated` after a few minutes | Refresh the token, or sign in again |
| Swagger Try it out fails in the browser | Use the Authorize button, and open Swagger from `127.0.0.1` or `localhost` to match the CORS allowlist |
| Port already in use | Set `CROWAPI_PORT` and `CROWAPI_SWAGGER_PORT` |

## Versioning

The current contract is `/api/v1`. Authentication is required on that contract. Clients written for the previous unauthenticated API must sign in and send a bearer token. Request and response bodies of the business routes are unchanged, except that unknown JSON fields are now rejected and reports are paginated.
