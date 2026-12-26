# Test report

Date: 2026-12-26
Branch: `redesign/security-api`
Environment: Windows, MSVC, vcpkg, Debug build `out/build/x64-debug`

## Commands

```bat
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug
cmake --preset x64-release
cmake --build --preset x64-release
```

## Results

| Suite | Result |
|---|---|
| Debug tests after the redesign | 62 passed, 0 failed |
| OpenAPI tests after the login request body was added | 3 passed, 0 failed |
| Release build | Succeeded |

The baseline before the redesign was 51 passed and 2 failed. Those two failures were `DatabaseFileTest` cases that could not create a folder under `%TEMP%`. They now write under the test working directory and pass.

No formatter or compiler warning-as-error gate is configured. The build uses `/W4`.

## Security tests

`tests/AuthTests.cpp` covers:

- anonymous read and write rejected
- identical login errors for an unknown user and a wrong password
- account lock after repeated failures
- viewer forbidden to create a department
- refresh-token rotation and reuse detection
- TOTP verification
- unknown JSON fields rejected
- idempotent create replay
- logout revoking the access token

## Live check

A Release build was started on ports 18080 and 18081 with a separate database. Verified:

- `GET /health` returned 200
- anonymous `GET /api/v1/departments` returned 401
- wrong password returned 401
- bootstrap admin had to change the password
- department create, validation error, and sorted list succeeded
- Swagger UI listed 52 operations and returned a real login response

## Not run

- Docker image rebuild after the authentication change
- Coverage measurement
- clang-format, which is not installed
- A CVE scanner, which is not installed

## Limitations

The OpenAPI document marks authentication on business routes, but several auth request bodies besides login are still described only by the user guide. The route test checks that every documented operation exists.
