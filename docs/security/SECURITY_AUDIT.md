# Security audit

## Scope

| Item | Value |
|---|---|
| Application | CrowApi, HTTP API for a food-company department |
| Audited commit | `f56c7fa` |
| Date | 2026-12-26 |
| Auditor | Review of the source in this repository, plus the baseline test run |
| In scope | API process, Swagger UI process, SQLite file, Docker image, Compose file, configuration |
| Out of scope | Third-party systems, production data, the unpkg.com CDN beyond noting the dependency |

## Methodology

1. Read every source, build, test, and deployment file.
2. Map how data enters, is stored, and leaves the process.
3. Build a STRIDE threat model for the trust boundaries that actually exist.
4. Run the existing test suite. Those tests call the real routes with no credentials, which confirms that writes succeed anonymously.
5. Check configuration defaults in Crow 1.3.5 headers shipped by vcpkg: bind address `0.0.0.0`, request body limit `UINT64_MAX`.
6. Search the repository for committed secrets. None were found. No secret values are reproduced here.

Limitations: no dynamic test was run against a listening server during the audit, because the baseline already proves the routes through `handle_full`. Dependency versions are the ones pinned by the vcpkg baseline; no separate CVE database scan was available on this PC (`osv-scanner` and `gitleaks` are not installed).

## Architecture and data flow

```
Client --HTTP--> Crow on CROWAPI_PORT (default 8080, all interfaces)
                    |
                    +--> route handler --> service --> SQLite file
                    |
                    +--> JSON response, Crow access log

Browser --HTTP--> swaggercpp UI on CROWAPI_SWAGGER_PORT (default 8081)
                    |
                    +--> loads swagger-ui from unpkg.com
                    +--> "Try it out" calls the API URL in the OpenAPI document
```

Data that enters the system:

- JSON bodies: department, employee, product, batch, movement, and quality-check fields, including employee full names.
- Path and query strings.
- The quick-log department name.

Data that is stored:

- SQLite tables `departments`, `employees`, `attendance`, `products`, `batches`, `stock_movements`, `quality_checks`, `activity_log`.
- Employee names and positions are personal data. There are no passwords, tokens, or payment data.

Data that leaves the system:

- JSON responses containing those records.
- Process logs written by Crow, including request paths.
- The OpenAPI document served by Swagger UI.

There is no authentication flow, no session, no file upload, no webhook, and no background job.

## Threat model

Assets: inventory integrity, quality-control results, employee attendance, employee names, the SQLite file.

Attackers:

- Anyone who can open a TCP connection to the API port.
- A web page that causes a browser to call the API, because CORS allows every origin.
- A local user who can read the database file.

Trust boundaries:

- Network to process. Today this boundary enforces nothing.
- Process to SQLite file. The process is the only writer. File permissions are whatever the operating system gives the account that starts it.
- Browser to Swagger UI. The UI is a separate origin from the API, so API calls from Swagger depend on CORS.

Assumptions that the current code relies on, and that are not safe:

- The API is only reachable from a trusted network.
- No browser on that network will call it from another origin.

Abuse cases that succeed today: read every employee, change stock, approve or reject a batch, delete a department's unused records, and fill the database, all without an account.

## Findings

| ID | Severity | Component | Likelihood | Status |
|---|---|---|---|---|
| SEC-01 | Critical | Routes | High | Open |
| SEC-02 | High | Process bind address | High | Open |
| SEC-03 | High | CORS | High | Open |
| SEC-04 | High | Request handling | Medium | Open |
| SEC-05 | High | Stock and quality writes | Medium | Open |
| SEC-06 | Medium | Reports | Medium | Open |
| SEC-07 | Medium | Quick log | Medium | Open |
| SEC-08 | Medium | Transport and headers | Medium | Open |
| SEC-09 | Medium | Logging and audit | Medium | Open |
| SEC-10 | Medium | SQLite file | Medium | Open |
| SEC-11 | Low | JSON bodies | Medium | Open |
| SEC-12 | Low | Swagger UI | Medium | Open |
| SEC-13 | Low | Error responses | Low | Open |
| SEC-14 | Info | Tests | High in this environment | Open |

### SEC-01 — No authentication or authorization

Severity: Critical. Component: `CrowApi/Routes.cpp`, `CrowApi/CrowApi.cpp`.

Evidence: `registerRoutes` installs handlers with no credential check. The baseline tests create departments, move stock, and record quality checks with no `Authorization` header. The README says the API has no authentication.

Impact: any client that can reach the port can read employee names and change stock and quality results.

Likelihood: High whenever the port is reachable.

Remediation: require a server-side session on every route except health, login, MFA completion, token refresh, and password-reset completion. Enforce roles on the server for every write, delete, and administrative read.

### SEC-02 — The API listens on every interface

Severity: High. Component: `CrowApi/CrowApi.cpp`.

Evidence: the process calls `app.port(...).run_async()` and never calls `bindaddr`. Crow 1.3.5 defaults `bindaddr_` to `0.0.0.0`.

Impact: combined with SEC-01, the API is reachable from the local network, not only from this machine.

Likelihood: High for a source build. The Compose file publishes the port on `127.0.0.1` only, which reduces this for that deployment path.

Remediation: default the bind address to `127.0.0.1`. The container sets `CROWAPI_BIND=0.0.0.0` because the published port is already limited by Compose or by the operator.

### SEC-03 — CORS allows every origin

Severity: High. Component: `Config.cpp`, `CrowApi.cpp`.

Evidence: `CROWAPI_CORS_ORIGIN` defaults to `*`, and Crow's CORS middleware then answers with `Access-Control-Allow-Origin: *` and allows every method and header.

Impact: a page in the user's browser can read API responses if the API is reachable from that browser. There are no cookies today, so this is a read and write exposure rather than a session theft, but it still bypasses the browser's same-origin boundary.

Likelihood: High while the default remains `*`.

Remediation: replace the wildcard with an explicit allowlist. Do not allow `*` together with credentials.

### SEC-04 — No request-size limit, rate limit, or timeout suited to abuse

Severity: High. Component: Crow defaults, `Routes.cpp`.

Evidence: Crow's `max_payload_` defaults to `UINT64_MAX`. The application never sets `max_payload`. There is no rate limit. `parseBody` reads `request.body` with no application limit of its own.

Impact: a client can send a very large body and exhaust memory. Login does not exist yet; once it does, the same gap would allow password guessing unless a stricter limit is added.

Likelihood: Medium.

Remediation: set a small maximum body size, add rate limits, with a stricter limit on authentication routes, and keep Crow's connection timeout.

### SEC-05 — Writes are not safe to retry, and any caller can perform them

Severity: High. Component: inventory and attendance routes.

Evidence: `POST /api/v1/batches/{id}/movements` changes stock every time it is called. A retried request after a lost response applies the movement twice. The same is true of check-in only in the sense that the second call is rejected; a retried batch creation can create a second lot only if the lot code differs. There is no idempotency key. Combined with SEC-01, the caller is anonymous.

Impact: stock balances can be wrong after a client retry, and an unauthenticated caller can cause that.

Likelihood: Medium.

Remediation: require authentication, and honor an `Idempotency-Key` on POST requests that create records or change stock.

### SEC-06 — Report queries are unbounded

Severity: Medium. Component: `InventoryService::lowStock`, `InventoryService::expiring`.

Evidence: both return every matching row in one `data` array. List endpoints cap `limit` at 200; reports do not.

Impact: a large catalog produces a large response and a large query.

Likelihood: Medium as data grows.

Remediation: apply the same bounded pagination to reports.

### SEC-07 — The department path segment has no length limit

Severity: Medium. Component: `POST /department/{name}`.

Evidence: `handleDepartment` stores the decoded path segment with no maximum length. JSON text fields are capped; this path is not.

Impact: a very long path is stored and echoed.

Likelihood: Medium.

Remediation: reject a department name longer than the same limit used for other names, after decoding.

### SEC-08 — No TLS and no security headers

Severity: Medium. Component: process and deployment.

Evidence: the API speaks plain HTTP. Responses do not set `X-Content-Type-Options`, `Cache-Control`, `Referrer-Policy`, or a frame policy. Swagger UI is a separate plain-HTTP server.

Impact: credentials added later would travel in clear text on an untrusted network. Browsers may MIME-sniff responses.

Likelihood: Medium. Acceptable only on a loopback or a trusted network behind a TLS proxy.

Remediation: set security headers on API responses, send `Cache-Control: no-store` on authenticated responses, and document that TLS belongs on a reverse proxy. Do not pretend the process terminates TLS.

### SEC-09 — No security audit trail

Severity: Medium. Component: logging.

Evidence: Crow logs method and path. There is no record of who changed stock, who signed a quality check, or who signed in, because there is no identity. Failed requests are not distinguished as security events.

Impact: an incident cannot be reconstructed beyond the HTTP log.

Likelihood: Medium.

Remediation: write an append-only audit row for sign-in, sign-out, failed sign-in, password and MFA changes, role changes, and business writes. Do not log passwords, tokens, or recovery codes.

### SEC-10 — The database file is not protected beyond filesystem permissions

Severity: Medium. Component: `Database.cpp`, `data/crowapi.db`.

Evidence: the file is created with the process account's default permissions. It is not encrypted. `data/` is gitignored, which is correct. The local file currently holds 2 department rows.

Impact: anyone who can read the file can read employee names and inventory. After authentication is added, the file will also hold password hashes and token hashes, which must stay unreadable to other local users.

Likelihood: Medium on a shared machine.

Remediation: keep the database out of Git, document restrictive file permissions, and store only password hashes and token hashes, never the secrets themselves. Full-disk or file encryption is an operator control.

### SEC-11 — Unknown JSON fields are ignored

Severity: Low. Component: `BodyReader`.

Evidence: readers ask for known fields and ignore the rest.

Impact: a client can believe a misspelled field was applied. This is not mass assignment today, because unknown fields are not written.

Likelihood: Medium.

Remediation: reject unknown fields.

### SEC-12 — Swagger UI depends on a public CDN and is unauthenticated

Severity: Low. Component: swaggercpp UI server.

Evidence: the UI HTML loads scripts from `unpkg.com`. The UI port has no authentication. The OpenAPI document describes the API but does not itself grant access once the API requires a token.

Impact: the documentation page is visible to anyone who can reach the Swagger port. A compromised CDN script would run in the documentation origin.

Likelihood: Medium for visibility, Low for CDN compromise.

Remediation: keep Swagger on its own port, default that port to loopback, and document the CDN dependency. API authorization must not depend on the UI being private.

### SEC-13 — Error responses are safe, with one log detail

Severity: Low. Component: `Routes.cpp`.

Evidence: clients receive a generic `internal_error`. SQLite exception text is written to the server log, not to the client. Unique-constraint errors return the column name, which is useful and not secret.

Impact: log files may contain SQL text. They do not contain credentials today.

Likelihood: Low.

Remediation: keep client errors generic. Do not add request bodies to logs.

### SEC-14 — Two database tests fail in this environment

Severity: Info. Component: `tests/DatabaseTests.cpp`.

Evidence: both file-backed tests fail with `Access is denied` while creating a folder under `%TEMP%`.

Impact: the baseline is not fully green on this machine. This is not a product vulnerability.

Remediation: point those tests at a directory the test process can write.

## Positive controls already present

- SQL values are bound parameters. A test stores SQL text as a department name.
- Foreign keys are enabled. Deletes that would orphan history are refused.
- Stock updates run in a transaction, and a concurrency test shows that parallel withdrawals do not oversell.
- List endpoints cap `limit` at 200.
- Validation reports each invalid field and does not echo internal errors.
- The container runs as an unprivileged user.
- Compose publishes ports on loopback.
- The database directory is gitignored.
- The vcpkg baseline pins dependency versions.

## Dependencies and configuration

| Package | Version in the baseline | Role |
|---|---|---|
| crow | 1.3.5 | HTTP server |
| sqlite3 | 3.55.0 | Database |
| sqlitecpp | 3.3.3 | SQLite wrapper |
| nlohmann-json | 3.12.0 | JSON |
| swaggercpp | 0.4.0 | OpenAPI and Swagger UI |
| gtest | 1.18.0 | Tests |

No credentials are committed. The license file still contains the placeholders `[year]` and `[fullname]`; that is not a security issue.

Configuration defaults that are unsafe: bind address, CORS `*`, unlimited body size, Swagger host `127.0.0.1` locally but `0.0.0.0` in the image.

## Residual risks that this pass cannot remove

- The process does not terminate TLS. A reverse proxy must do that before the API is exposed beyond loopback.
- Swagger UI loads scripts from unpkg.com.
- SQLite encryption at rest is not provided by the application.
- There is no email or SMS channel, so verification and reset messages cannot be delivered by the API. Recovery has to use an administrator-issued one-time token, handed over outside the API.
- Passkeys and WebAuthn are not implemented. The API has no browser session of its own; Swagger UI is documentation, not the product UI. TOTP and recovery codes cover the second factor.

## Remediation checklist

| Finding | Planned fix |
|---|---|
| SEC-01 | Authentication, sessions, roles, server-side checks |
| SEC-02 | Default bind address `127.0.0.1` |
| SEC-03 | Explicit CORS allowlist |
| SEC-04 | Body limit and rate limits |
| SEC-05 | Idempotency keys on creating POST requests |
| SEC-06 | Paginated reports |
| SEC-07 | Length limit on the quick-log department name |
| SEC-08 | Security headers and documented TLS proxy |
| SEC-09 | Audit log |
| SEC-10 | Hash secrets; document file permissions |
| SEC-11 | Reject unknown JSON fields |
| SEC-12 | Document Swagger exposure; keep API authorization independent |
| SEC-13 | Keep generic client errors |
| SEC-14 | Writable test directory |
