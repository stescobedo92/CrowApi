# Performance report

Date: 2026-12-26

## Critical paths

- Access-token lookup on every authenticated request
- Department, employee, and product lists
- Prefix search
- Login, which is intentionally slow because it verifies an Argon2id hash

## Lookups

| Path | Before | After | Why it is correct |
|---|---|---|---|
| Session lookup | No sessions existed | Unique index on `sessions.access_hash`, `SEARCH ... access_hash=?` | The presented token is hashed and found by the unique index |
| Department prefix search | Full list only | `SEARCH departments USING COVERING INDEX sqlite_autoindex_departments_1` for `name LIKE 'D%'` | The unique name index can serve a prefix match |
| Product prefix search | No name index | Index `products_name` exists. On the one-row demo table the planner chose `SCAN products USING COVERING INDEX products_name` | The index is available; SQLite may still scan a tiny table |
| Role check | None | Hash map from role to a hash set of permissions | Average O(1) membership |
| Rate limit | None | Hash map from client key to a timestamp queue, pruned to the last minute | Average O(1) lookup per request |

List queries were already paginated and use bound parameters. Reports were unbounded and now use the same page limit.

## Measurement

On the local Release build, 15 `GET /health` requests averaged 1.26 ms and the slowest was 1.69 ms. Health does not hash a password or touch a session.

Login is slower by design. The test suite spends about 1.3 seconds per API test fixture because each fixture hashes and verifies passwords with Argon2id interactive parameters. That cost is the password control, not a regression to remove.

## Caching

There is no session cache. Each request looks up the token hash in SQLite so that logout and revocation take effect immediately.

## Remaining risks

- Prefix search with a leading wildcard is not offered, because it could not use the index.
- The rate-limit map is cleared if it grows past 10,000 keys. That is a memory bound, and it briefly resets counters.
- Argon2id uses libsodium interactive limits. A public deployment may want the moderate limits, at a higher CPU cost.
