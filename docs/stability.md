# Stability and Version Compatibility

Gungnir is a young project. Version 1.0.3 marks a **stable core** and a set
of **preview** features. The version number covers the stable core only.

## Stability tiers

**Stable core.** Every change is tested by the full CI suite on Linux. Breaking
changes need a new major version.

- The `.gnr` language, compiler and diagnostics (contract `1.0`)
- The native C++ API and ABI (contract `1.0`, ABI epoch `1`)
- The HTTP/1.1 runtime, routing, middleware, requests and responses
- Validation, sessions, authentication and authorization
- Models, the ORM and migrations on **SQLite**
- Spear views, local disk storage and the `gungnir` / `gungnirc` CLI

**Preview.** These features work and have tests, but they have little
production use. Their APIs and behaviour may change in a minor release; any
change is listed in the [Changelog](../CHANGELOG.md). Test them against your own
infrastructure before you deploy them.

- PostgreSQL, MySQL, SQL Server and MongoDB adapters
- Redis: cache, sessions, queues, rate limiting and distributed locks
- Queues, jobs and the scheduler
- Mail (SMTP) and notifications
- S3-compatible object storage
- HTTP/2, WebSocket and built-in TLS termination
- OTLP export and external observability

A preview feature moves into the stable core once it has a stable API and
broad CI coverage, and production use has shown no open correctness issues.

## Check your installed version

Verify your installed tools with:

```sh
gungnir --version
gungnirc --version
gungnirc --print-contract
```

The package version is `1.0.3`, the language/compiler/diagnostic contract
is `1.0`, and the native API contract is `1.0` with ABI epoch `1`.

## Upgrade an application

Generated C++ must be **regenerated and rebuilt** using the matching
Gungnir compiler and native runtime SDK. Native compatibility additionally
depends on the operating system, architecture, compiler, C++ standard
library and compiled adapters.

Install the intended SDK, confirm its `PATH`/`GUNGNIR_CMAKE_PREFIX`,
then rebuild your project. Re-test database and external service
connections before deployment.

See [SDK Packages](sdk-packages.md),
[Native API and ABI](native-api-abi.md) and
[Upgrading](upgrading.md).
