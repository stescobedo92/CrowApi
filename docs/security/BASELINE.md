# Baseline

Date: 2026-12-26
Commit: `f56c7fa`
Branch created for the redesign: `redesign/security-api`
Working tree before any edit: clean. No uncommitted user changes.

## What the application is

CrowApi is a backend HTTP API written in C++23. It is not a desktop, mobile, or full-stack application, and it has no graphical interface of its own. Swagger UI is served by the swaggercpp library on a second port and loads its scripts from unpkg.com.

| Concern | What the code uses |
|---|---|
| Language | C++23 |
| HTTP | Crow 1.3.5 |
| JSON | nlohmann-json 3.12.0 |
| Database | SQLite 3.55.0 through SQLiteCpp 3.3.3, file `data/crowapi.db` |
| API docs | swaggercpp 0.4.0 |
| Packages | vcpkg manifest, baseline `d3b6bd4f6f02689390053d2bbdd9ac47f35ecac0` |
| Build | CMake 3.21+, Ninja, MSVC on this PC |
| Tests | GoogleTest 1.18.0, run by CTest |
| Deploy | Dockerfile and `compose.yaml` |

## Configuration names

`CROWAPI_PORT`, `CROWAPI_SWAGGER_PORT`, `CROWAPI_SWAGGER_HOST`, `CROWAPI_OPEN_BROWSER`, `CROWAPI_DB_PATH`, `CROWAPI_PUBLIC_URL`, `CROWAPI_CORS_ORIGIN`. No secret values are defined by the application.

## Authentication before the redesign

None. Every route, including writes, is reachable without credentials. The README states this.

## Commands

| Command | Result |
|---|---|
| `cmake --build --preset x64-debug` | Succeeded. Nothing to rebuild. |
| `ctest --preset x64-debug` | 51 passed, 2 failed, out of 53. |

The two failures are pre-existing in this environment and are not caused by the redesign:

- `DatabaseFileTest.KeepsTheDataAfterReopening`
- `DatabaseFileTest.RefusesADatabaseFromANewerVersion`

Both throw `create_directories: Access is denied` for a folder under `%TEMP%`. The same tests are expected to pass once they write under a directory the test process is allowed to create. That fix is tracked with the test work, not treated as a regression.

There is no formatter, linter, or type checker configured in the repository. `cppcheck` is installed on this PC and is used later as an additional check.

## Local data

`data/crowapi.db` exists, is ignored by Git, and uses schema version 1. It contains 2 departments and no employees, products, batches, or activity. The redesign must migrate this file without dropping those rows. The file is not committed.
