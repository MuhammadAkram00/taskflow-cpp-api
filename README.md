<div align="center">

# TaskFlow · C++ REST API

### Small API. Persistent data. Clear contracts.

Create and track tasks through a JSON API built with **C++17**, **SQLite**, and **cpp-httplib**.

[Quick start](#quick-start) · [API reference](#api-reference) · [Tests](#tests) · [Design](#design)

</div>

---

## What it does

TaskFlow is a backend learning project that turns a task list into a REST API. Tasks stay in SQLite when the server restarts. It demonstrates HTTP routing, input validation, prepared SQL statements, C++ resource ownership, and testing against a real server.

- Create, read, update, and delete tasks with meaningful HTTP status codes.
- Filter by completion and paginate results in a stable order.
- Reject malformed JSON, invalid fields, and oversized request bodies.
- Store data with prepared statements and automatically release SQLite resources.
- Handle concurrent requests with a four-worker HTTP pool and serialized database access.
- Run integration tests using Python's standard library.

## Quick start

**Requirements:** a C++17 compiler, Make, Python 3.8+, SQLite 3 headers and library, and internet access for the first dependency download. Tested locally with Apple Clang 21 on macOS. Linux setup is provided but has not been verified in this environment.

On macOS, install Apple's Command Line Tools if needed:

```sh
xcode-select --install
```

On Ubuntu/Debian:

```sh
sudo apt-get update
sudo apt-get install g++ make python3 libsqlite3-dev
```

Then clone, build, and run:

```sh
git clone https://github.com/MuhammadAkram00/taskflow-cpp-api.git
cd taskflow-cpp-api
make
./build/taskflow
```

The server listens on **http://127.0.0.1:8080** and creates `tasks.db` in the current directory. Stop it with Ctrl+C. Customize the port or database path:

```sh
./build/taskflow --port 9090 --db ./my-tasks.db
```

`make` downloads two version-pinned headers into `.deps/`, verifies their SHA-256 hashes, and compiles the server. Subsequent builds work offline with that cache. No package manager or API key is required. See [THIRD_PARTY.md](THIRD_PARTY.md) for upstream versions and licenses.

## Try it

Run these commands in another terminal while the server is running:

```sh
# Check that the server is ready
curl http://127.0.0.1:8080/health

# Create a task (201 Created, with a Location header)
curl -i -X POST http://127.0.0.1:8080/api/tasks \
  -H 'Content-Type: application/json' \
  -d '{"title":"Build my first C++ API","description":"Practice REST and SQLite"}'

# List unfinished tasks
curl 'http://127.0.0.1:8080/api/tasks?completed=false&limit=10&offset=0'

# Mark the task complete; replace 1 with the returned ID
curl -X PATCH http://127.0.0.1:8080/api/tasks/1 \
  -H 'Content-Type: application/json' -d '{"completed":true}'

# Delete it (204 No Content)
curl -i -X DELETE http://127.0.0.1:8080/api/tasks/1
```

Example task response (ID and timestamp vary):

```json
{
  "id": 1,
  "title": "Build my first C++ API",
  "description": "Practice REST and SQLite",
  "completed": false,
  "created_at": "2026-11-11T19:30:00Z"
}
```

## API reference

| Method | Path | Success | Purpose |
| --- | --- | --- | --- |
| GET | `/` | 200 | API name, version, and endpoint list |
| GET | `/health` | 200 | Liveness check |
| POST | `/api/tasks` | 201 | Create a task |
| GET | `/api/tasks` | 200 | List tasks |
| GET | `/api/tasks/{id}` | 200 | Retrieve one task |
| PATCH | `/api/tasks/{id}` | 200 | Change supplied fields |
| DELETE | `/api/tasks/{id}` | 204 | Delete a task |

**Task fields**

| Field | Type | Rules |
| --- | --- | --- |
| `title` | string | Required on create; trimmed; 1–120 UTF-8 bytes; no control characters |
| `description` | string | Optional; default `""`; at most 2,000 UTF-8 bytes |
| `completed` | boolean | Optional; default `false` |
| `id`, `created_at` | generated | Read only; IDs are positive 64-bit integers, timestamps are UTC |

POST and PATCH accept `Content-Type: application/json` (an optional charset is accepted). PATCH requires at least one writable field and preserves omitted fields. Unknown fields and `null` values are rejected. The request body limit is 16 KiB.

**List parameters:** `completed=true|false`, `limit=1..100` (default 20), and `offset=0..2147483647` (default 0). Unknown or repeated parameters return 400. Results are ordered by ascending ID. `count` is the number of items on the current page, not the total number of matching tasks.

```json
{"tasks": [], "count": 0, "limit": 20, "offset": 0}
```

Application errors use `{"error":"message"}` with status 400 for invalid input, 404 for missing tasks/routes, 413 for oversized bodies, 415 for an unsupported content type, or 500 for unexpected failures. Database details are logged locally and not returned to clients. Unsupported methods are treated as unmatched routes. `/health` is a liveness check, not an ongoing database readiness probe.

## Tests

```sh
make test
```

The suite launches the compiled server on a temporary local port and uses a separate temporary database for each test. It exercises the full task lifecycle, filtering, pagination, malformed input, field boundaries, content type and payload limits, missing IDs, SQL-like strings, concurrent writes, and persistence after a process restart. It never uses your normal `tasks.db`.

To rerun without recompiling:

```sh
python3 test_api.py ./build/taskflow
```

## Design

```text
HTTP request → cpp-httplib routes → JSON validation → Database → SQLite file
HTTP response ← JSON + status code ← task / error ← prepared statements
```

| File | Responsibility |
| --- | --- |
| `main.cpp` | Server configuration, routing, validation, JSON responses |
| `database.hpp` | SQLite RAII wrappers and task storage |
| `test_api.py` | Black-box HTTP integration tests |
| `bootstrap.py` | Fetch and checksum the pinned dependencies |
| `Makefile` | Build, run, test, and clean commands |

**Tradeoffs:** SQLite keeps setup small. A mutex protects a shared connection and the whole partial-update operation, so database requests are serialized within one server process. WAL mode provides durable local storage. This is a single-user, local portfolio project: it binds only to loopback and does not implement authentication, TLS, rate limiting, schema migrations, or coordination between multiple server processes. Those are future improvements before any public deployment.

## Development

Created as an AI-assisted portfolio learning project for Muhammad Akram. The repository includes the complete source and tests so its behavior can be inspected, reproduced, and extended. No production usage or performance claims are implied.

## License

Project code: [MIT](LICENSE). Third-party dependencies retain their upstream licenses.
