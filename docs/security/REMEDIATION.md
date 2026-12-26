# Remediation plan

Audited commit: `f56c7fa`
Implementation commit: the authentication commit on `redesign/security-api`

## Target architecture

- The API binds to loopback by default.
- Every business route requires a bearer access token.
- Roles are checked on the server.
- Passwords use Argon2id. Tokens and recovery codes are stored as SHA-256 hashes. TOTP secrets are sealed with a local key file.
- There is no mail channel, so accounts are created by an admin and password reset uses an admin-issued one-time token.

## Data classes

| Class | Examples | Storage | Logs |
|---|---|---|---|
| Credentials | passwords, tokens, recovery codes, TOTP secrets | hashes or sealed secrets only | never |
| Personal data | employee names, usernames | SQLite | audit rows store the action, not the password |
| Business data | stock, quality results | SQLite | not written to the process log beyond the request path |

## Migration and rollback

Schema version 1 databases are copied with `VACUUM INTO` to `<database>.v1.bak`, then upgraded to version 2. Existing department rows stay in place. To roll back, stop the API and replace the database file with the `.v1.bak` copy. The version 2 program will refuse a database newer than itself, and the version 1 program will refuse version 2.

Existing business data has no user accounts. The first start of the new version requires bootstrap credentials. No previous password has to be migrated.

## Acceptance criteria

- An anonymous business request returns 401.
- A viewer cannot create a department.
- A failed login does not reveal whether the username exists.
- Refresh-token reuse revokes the session.
- The Release build starts and Swagger UI lists the authenticated operations.

## Finding status

| ID | Status |
|---|---|
| SEC-01 | Fixed: bearer sessions and server-side roles |
| SEC-02 | Fixed: default bind address `127.0.0.1` |
| SEC-03 | Fixed: explicit CORS allowlist, `*` rejected |
| SEC-04 | Fixed: 64 KiB body limit and per-minute rate limits |
| SEC-05 | Fixed: `Idempotency-Key` on creating POST requests |
| SEC-06 | Fixed: reports use `limit` and `offset` |
| SEC-07 | Fixed: quick-log department name length is limited |
| SEC-08 | Partly fixed: security headers are set. TLS remains a reverse-proxy task |
| SEC-09 | Fixed: audit events for sign-in, lockout, password, MFA, and account changes |
| SEC-10 | Partly fixed: secrets are hashed. File permissions remain an operator task |
| SEC-11 | Fixed: unknown JSON fields are rejected |
| SEC-12 | Documented: Swagger stays on its own port and does not grant API access |
| SEC-13 | Unchanged: client errors stay generic |
| SEC-14 | Fixed: database file tests use the working directory |

## Residual risk

TLS, database file permissions, and the Swagger CDN dependency remain. See the audit.
