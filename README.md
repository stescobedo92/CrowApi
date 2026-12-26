# CrowApi

REST API to manage a department of a food company: who is working, which products and batches there are, how much stock can be used, and whether each batch has passed quality control.

It is written in C++23 with [Crow](https://crowcpp.org), stores its data in a local SQLite file and serves its own Swagger UI through [swaggercpp](https://vcpkg.io/en/package/swaggercpp).

- [Getting started](#getting-started)
- [Configuration](#configuration)
- [How it works](#how-it-works)
- [Endpoints](#endpoints)
- [Request and response examples](#request-and-response-examples)
- [Errors](#errors)
- [Tests](#tests)
- [Project layout](#project-layout)

## Getting started

### With Docker

```sh
docker compose up --build -d
```

- API: <http://localhost:8080>
- Swagger UI: <http://localhost:8081>

The first build compiles every dependency, so it takes a while; later ones reuse them. The database lives in the `crowapi-data` volume and survives restarts. If those ports are taken, choose others:

```sh
API_PORT=9000 SWAGGER_PORT=9001 docker compose up -d
```

In PowerShell, set them first with `$env:API_PORT = "9000"`.

Without Compose:

```sh
docker build -t crowapi .
docker run -d --name crowapi -p 127.0.0.1:8080:8080 -p 127.0.0.1:8081:8081 -v crowapi-data:/data crowapi
```

### From source

You need CMake 3.21 or later, Ninja, a C++23 compiler (Visual Studio 2022 or later, or GCC 14) and [vcpkg](https://learn.microsoft.com/vcpkg/get_started/get-started), with `VCPKG_ROOT` pointing to it. The Visual Studio developer prompts already set `VCPKG_ROOT` when its vcpkg component is installed. vcpkg downloads and builds the libraries in `vcpkg.json` the first time you configure.

On Windows, from the *x64 Native Tools Command Prompt*:

```bat
cmake --preset x64-release
cmake --build --preset x64-release
out\build\x64-release\CrowApi\CrowApi.exe
```

On Linux:

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
./out/build/linux-debug/CrowApi/CrowApi
```

Swagger UI opens in your browser when the program starts. The page loads its scripts from unpkg.com, so it needs an internet connection; the API does not.

## Configuration

Everything is set through environment variables.

| Variable | Default | In the Docker image | Purpose |
|---|---|---|---|
| `CROWAPI_PORT` | `8080` | `8080` | Port of the API |
| `CROWAPI_SWAGGER_PORT` | `8081` | `8081` | Port of Swagger UI |
| `CROWAPI_SWAGGER_HOST` | `127.0.0.1` | `0.0.0.0` | Address Swagger UI listens on |
| `CROWAPI_OPEN_BROWSER` | `true` | `false` | Open Swagger UI on start |
| `CROWAPI_DB_PATH` | `data/crowapi.db` | `/data/crowapi.db` | SQLite file, created if missing |
| `CROWAPI_PUBLIC_URL` | `http://localhost:<port>` | same | Where Swagger UI sends its requests |
| `CROWAPI_BIND` | `127.0.0.1` | `0.0.0.0` | Address the API listens on |
| `CROWAPI_CORS_ORIGIN` | Swagger UI origins | same | Comma-separated browser origins. `*` is rejected |
| `CROWAPI_BOOTSTRAP_USERNAME` | unset | unset | First admin, used only when the database has no users |
| `CROWAPI_BOOTSTRAP_PASSWORD` | unset | unset | Password for that first admin |

Dates and times use the time zone of the machine. In a container, set `TZ`, for example `TZ=America/Mexico_City`; it decides when a batch counts as expired.

The API requires a bearer token on every business route. See the [user guide](docs/user-guide/README.md), the [security audit](docs/security/SECURITY_AUDIT.md), the [test report](docs/testing/TEST_REPORT.md), and the [performance report](docs/performance/PERFORMANCE_REPORT.md).

On the first start, set `CROWAPI_BOOTSTRAP_USERNAME` and `CROWAPI_BOOTSTRAP_PASSWORD`. The bootstrap password must be at least 12 characters. The new admin must change that password before using the API.

A version 1 database is backed up to `<database>.v1.bak` and migrated to schema version 2. Existing departments and other business rows are kept.

## How it works

- A **department** has **employees** and **products**.
- Employees **check in** and **check out**. Nobody can be checked in twice at once.
- Products are made in **batches**. A new batch starts in `quarantine`.
- A **quality check** decides the status of the batch. It is `approved` when the temperature is within the range of the product, the packaging and the label are fine, and it has not expired. Otherwise it is `rejected`, and `failures` says why.
- Every change of stock is a **movement**: `in`, `out` or `waste`. Stock can only go `out` of an approved batch that has not expired. `waste` is always accepted.
- `available_stock` of a product only counts approved batches that have not expired.

Records with history cannot be deleted. To retire an employee, update them with `"active": false`.

## Endpoints

| Method | Path | Purpose |
|---|---|---|
| GET | `/health` | Tell whether the API is responding |
| GET, POST | `/api/v1/departments` | List, create |
| GET, PUT, DELETE | `/api/v1/departments/{id}` | Read, replace, delete |
| GET | `/api/v1/departments/{id}/summary` | Current state of the department |
| GET, POST | `/api/v1/employees` | List (`department_id`, `active`), create |
| GET, PUT, DELETE | `/api/v1/employees/{id}` | Read, replace, delete |
| POST | `/api/v1/employees/{id}/check-in` | Start a shift |
| POST | `/api/v1/employees/{id}/check-out` | End a shift |
| GET | `/api/v1/attendance` | List shifts (`employee_id`, `department_id`, `date`, `open`) |
| GET, POST | `/api/v1/products` | List (`department_id`, `category`), create |
| GET, PUT, DELETE | `/api/v1/products/{id}` | Read, replace, delete |
| GET, POST | `/api/v1/batches` | List (`product_id`, `status`, `expired`), create |
| GET | `/api/v1/batches/{id}` | Read |
| GET, POST | `/api/v1/batches/{id}/movements` | Stock history, record a movement |
| GET, POST | `/api/v1/batches/{id}/quality-checks` | Quality history, record a check |
| GET | `/api/v1/reports/low-stock` | Products below their minimum (`department_id`) |
| GET | `/api/v1/reports/expiring` | Batches expiring within `days`, 7 by default (`department_id`) |
| POST | `/input`, `/output`, `/department/{name}` | Quick log without identifying anyone |
| GET | `/api/v1/activity` | History of the quick log |

The names in parentheses are optional query parameters. Lists, except reports, also take `limit` (1 to 200, 50 by default) and `offset`, and return the total:

```json
{ "data": [], "pagination": { "limit": 50, "offset": 0, "total": 0 } }
```

## Request and response examples

These follow one another on an empty database. They use `curl` with the quoting of Bash; the bodies are the same from any client, including the *Try it out* button of Swagger UI. Every call below except login also needs `Authorization: Bearer <access_token>`. Sign in first, as described in the user guide.

### Create a department

```sh
curl -X POST http://localhost:8080/api/v1/departments \
  -H "Content-Type: application/json" \
  -d '{"name": "Dairy", "description": "Yogurt and cheese production"}'
```

`201 Created`

```json
{
  "id": 1,
  "name": "Dairy",
  "description": "Yogurt and cheese production",
  "created_at": "2026-12-23T04:35:50-06:00"
}
```

### Create an employee

```sh
curl -X POST http://localhost:8080/api/v1/employees \
  -H "Content-Type: application/json" \
  -d '{"department_id": 1, "code": "EMP-001", "full_name": "Ana Torres", "position": "Quality inspector"}'
```

`201 Created`

```json
{
  "id": 1,
  "department_id": 1,
  "department_name": "Dairy",
  "code": "EMP-001",
  "full_name": "Ana Torres",
  "position": "Quality inspector",
  "active": true,
  "created_at": "2026-12-23T04:35:50-06:00"
}
```

### Check in and out

```sh
curl -X POST http://localhost:8080/api/v1/employees/1/check-in
```

`201 Created`

```json
{
  "id": 1,
  "employee_id": 1,
  "employee_name": "Ana Torres",
  "department_id": 1,
  "check_in": "2026-12-23T04:35:50-06:00",
  "check_out": null,
  "worked_minutes": null
}
```

`POST /api/v1/employees/1/check-out` answers `200 OK` with the same record, now with `check_out` and `worked_minutes` filled in.

### Create a product

The temperature limits are optional.

```sh
curl -X POST http://localhost:8080/api/v1/products \
  -H "Content-Type: application/json" \
  -d '{
    "department_id": 1,
    "sku": "YOG-PLN-1KG",
    "name": "Plain yogurt 1 kg",
    "category": "Yogurts",
    "unit": "kg",
    "min_stock": 50,
    "min_temperature_c": 2,
    "max_temperature_c": 6
  }'
```

`201 Created`

```json
{
  "id": 1,
  "department_id": 1,
  "sku": "YOG-PLN-1KG",
  "name": "Plain yogurt 1 kg",
  "category": "Yogurts",
  "unit": "kg",
  "min_stock": 50.0,
  "available_stock": 0.0,
  "min_temperature_c": 2.0,
  "max_temperature_c": 6.0,
  "created_at": "2026-12-23T04:35:51-06:00"
}
```

`unit` is one of `kg`, `g`, `l`, `ml`, `unit` or `box`.

### Register a batch

```sh
curl -X POST http://localhost:8080/api/v1/batches \
  -H "Content-Type: application/json" \
  -d '{
    "product_id": 1,
    "lot_code": "YOG-2026-12-A",
    "quantity": 120.5,
    "production_date": "2026-12-20",
    "expiration_date": "2026-12-29",
    "employee_id": 1
  }'
```

`201 Created`

```json
{
  "id": 1,
  "product_id": 1,
  "product_name": "Plain yogurt 1 kg",
  "department_id": 1,
  "lot_code": "YOG-2026-12-A",
  "quantity": 120.5,
  "unit": "kg",
  "production_date": "2026-12-20",
  "expiration_date": "2026-12-29",
  "expired": false,
  "status": "quarantine",
  "created_at": "2026-12-23T04:35:51-06:00"
}
```

### Record a quality check

```sh
curl -X POST http://localhost:8080/api/v1/batches/1/quality-checks \
  -H "Content-Type: application/json" \
  -d '{"inspector_id": 1, "temperature_c": 4.2, "packaging_ok": true, "label_ok": true, "notes": "Sample of 5 units"}'
```

`201 Created`

```json
{
  "id": 1,
  "batch_id": 1,
  "inspector_id": 1,
  "inspector_name": "Ana Torres",
  "temperature_c": 4.2,
  "packaging_ok": true,
  "label_ok": true,
  "result": "approved",
  "failures": [],
  "notes": "Sample of 5 units",
  "created_at": "2026-12-23T04:35:51-06:00"
}
```

A batch measured at 9.5 °C with a wrong label would get:

```json
{
  "result": "rejected",
  "failures": ["temperature_out_of_range", "label"]
}
```

The possible failures are `temperature_out_of_range`, `packaging`, `label` and `expired`.

### Take stock out

```sh
curl -X POST http://localhost:8080/api/v1/batches/1/movements \
  -H "Content-Type: application/json" \
  -d '{"type": "out", "quantity": 80, "employee_id": 1, "reason": "Order 4512"}'
```

`201 Created`. `balance` is what is left in the batch.

```json
{
  "id": 2,
  "batch_id": 1,
  "employee_id": 1,
  "type": "out",
  "quantity": 80.0,
  "balance": 40.5,
  "reason": "Order 4512",
  "created_at": "2026-12-23T04:35:51-06:00"
}
```

### See what is about to expire

```sh
curl "http://localhost:8080/api/v1/reports/expiring?days=7"
```

`200 OK`. The soonest come first, and `days_left` is negative for batches that have already expired.

```json
{
  "data": [
    {
      "id": 1,
      "product_id": 1,
      "product_name": "Plain yogurt 1 kg",
      "department_id": 1,
      "lot_code": "YOG-2026-12-A",
      "quantity": 40.5,
      "unit": "kg",
      "production_date": "2026-12-20",
      "expiration_date": "2026-12-29",
      "expired": false,
      "status": "approved",
      "created_at": "2026-12-23T04:35:51-06:00",
      "days_left": 6
    }
  ]
}
```

### Get the summary of a department

```sh
curl http://localhost:8080/api/v1/departments/1/summary
```

`200 OK`. This one was taken after a second batch had been rejected. Batches with no stock left are not counted.

```json
{
  "department": { "id": 1, "name": "Dairy" },
  "employees": { "total": 1, "working": 1, "present": 1 },
  "products": { "total": 1, "low_stock": 1 },
  "batches": {
    "quarantine": 0,
    "approved": 1,
    "rejected": 1,
    "past_expiration": 0,
    "expiring_in_7_days": 1
  },
  "quality_checks": { "total": 2, "approved": 1, "rejected": 1, "approval_rate": 50.0 },
  "generated_at": "2026-12-23T04:35:51-06:00"
}
```

### Use the quick log

```sh
curl -X POST http://localhost:8080/input
```

`200 OK`

```json
{ "message": "Entry registered at 2026-12-23 04:35:51" }
```

## Errors

Every error has the same shape. `code` is stable, so programs should rely on it and not on `message`.

```sh
curl -X POST http://localhost:8080/api/v1/employees \
  -H "Content-Type: application/json" \
  -d '{"department_id": 9, "code": "", "position": "Operator"}'
```

`400 Bad Request`

```json
{
  "error": {
    "code": "validation_error",
    "message": "Some fields have invalid values",
    "details": [
      { "field": "code", "message": "cannot be empty" },
      { "field": "full_name", "message": "is required" },
      { "field": "department_id", "message": "there is no such department" }
    ]
  }
}
```

Taking stock out of a batch that is still in quarantine answers `409 Conflict`:

```json
{
  "error": {
    "code": "batch_not_approved",
    "message": "The batch has not passed quality control"
  }
}
```

| Status | Codes |
|---|---|
| 400 | `invalid_json`, `validation_error` |
| 404 | `not_found`, `route_not_found` |
| 405 | `method_not_allowed` |
| 409 | `duplicate`, `in_use`, `employee_inactive`, `already_checked_in`, `not_checked_in`, `batch_not_approved`, `batch_rejected`, `batch_expired`, `insufficient_stock` |
| 500 | `internal_error` |

## Tests

The tests use GoogleTest. They send requests through the real routes to an in-memory database, so they need no open port and leave your data alone.

```sh
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug
```

Use `linux-debug` on Linux, or run them in a container:

```sh
docker build --target test .
```

To build without them, configure with `-DCROWAPI_BUILD_TESTS=OFF`.

## Project layout

| Path | Contents |
|---|---|
| `CrowApi/CrowApi.cpp` | Startup: configuration, database, API and Swagger UI |
| `CrowApi/Routes.cpp` | HTTP routes, query parameters and error responses |
| `CrowApi/ApiDocs.cpp` | OpenAPI document |
| `CrowApi/StaffService.cpp` | Departments, employees and attendance |
| `CrowApi/InventoryService.cpp` | Products, batches, movements and quality checks |
| `CrowApi/ReportService.cpp` | Department summary |
| `CrowApi/OfficeFlow.cpp` | Quick log |
| `CrowApi/Database.cpp`, `CrowApi/Sql.cpp` | SQLite schema and helpers |
| `tests/` | GoogleTest tests |

## License

See [LICENSE.txt](LICENSE.txt).
