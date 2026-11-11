"""Black-box integration tests; standard library only, isolated SQLite files."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

BINARY = Path(sys.argv.pop(1) if len(sys.argv) > 1 else "build/taskflow").resolve()


class TaskFlowTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="taskflow-test-")
        self.addCleanup(self.directory.cleanup)
        self.process = None
        self.addCleanup(self.stop_server)
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            self.port = sock.getsockname()[1]
        self.base = "http://127.0.0.1:" + str(self.port)
        self.start_server()

    def start_server(self):
        self.process = subprocess.Popen(
            [str(BINARY), "--port", str(self.port), "--db", str(Path(self.directory.name) / "tasks.db")],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise RuntimeError("Server exited: " + str(self.process.communicate()))
            try:
                if self.request("GET", "/health")[0] == 200:
                    return
            except (URLError, OSError):
                time.sleep(0.02)
        raise RuntimeError("Server did not become ready")

    def stop_server(self):
        if self.process is not None:
            self.process.terminate()
            try:
                self.process.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.communicate()
            self.process = None

    def request(self, method, path, data=None, raw=None, content_type="application/json"):
        body = raw if raw is not None else (json.dumps(data).encode() if data is not None else None)
        request = Request(self.base + path, data=body, method=method,
                          headers={"Content-Type": content_type})
        try:
            response = urlopen(request, timeout=5)
        except HTTPError as error:
            response = error
        with response:
            payload = response.read()
            return response.status, json.loads(payload) if payload else None, response.headers

    def create(self, title="Learn C++", **extra):
        status, task, headers = self.request("POST", "/api/tasks", {"title": title, **extra})
        self.assertEqual(status, 201)
        self.assertEqual(headers["Location"], "/api/tasks/" + str(task["id"]))
        return task

    def assert_error(self, method, path, expected, **kwargs):
        status, body, _ = self.request(method, path, **kwargs)
        self.assertEqual(status, expected)
        self.assertIsInstance(body["error"], str)

    def test_health_and_discovery(self):
        self.assertEqual(self.request("GET", "/health")[1], {"status": "ok"})
        self.assertEqual(self.request("GET", "/")[1]["name"], "TaskFlow C++ API")

    def test_full_task_lifecycle(self):
        task = self.create("  Build an API  ", description="C++ and SQLite")
        self.assertEqual(task["title"], "Build an API")
        self.assertFalse(task["completed"])
        self.assertRegex(task["created_at"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
        path = "/api/tasks/" + str(task["id"])
        self.assertEqual(self.request("GET", path)[1], task)
        status, updated, _ = self.request("PATCH", path, {"completed": True})
        self.assertEqual(status, 200)
        self.assertTrue(updated["completed"])
        self.assertEqual(updated["description"], "C++ and SQLite")
        self.assertEqual(self.request("DELETE", path)[:2], (204, None))
        self.assert_error("GET", path, 404)
        self.assert_error("DELETE", path, 404)

    def test_filtering_and_stable_pagination(self):
        first = self.create("One", completed=True)
        second = self.create("Two")
        third = self.create("Three", completed=True)
        page = self.request("GET", "/api/tasks?completed=true&limit=1&offset=1")[1]
        self.assertEqual(page, {"tasks": [third], "count": 1, "limit": 1, "offset": 1})
        self.assertEqual(self.request("GET", "/api/tasks?completed=false")[1]["tasks"], [second])
        self.assertEqual(self.request("GET", "/api/tasks")[1]["tasks"], [first, second, third])

    def test_empty_page(self):
        self.assertEqual(self.request("GET", "/api/tasks")[1],
                         {"tasks": [], "count": 0, "limit": 20, "offset": 0})

    def test_invalid_json_and_object_shape(self):
        for value in (b"{", b"", b"null", b"[]", b"42", b"{}", b'{"title":"\xff"}'):
            with self.subTest(value=value):
                self.assert_error("POST", "/api/tasks", 400, raw=value)

    def test_field_validation(self):
        invalid = [{"description": "missing title"}, {"title": " "}, {"title": 7},
                   {"title": "x" * 121}, {"title": "a\nb"}, {"title": "x", "id": 1},
                   {"title": "x", "description": None}, {"title": "x", "description": "x" * 2001},
                   {"title": "x", "completed": "true"}, {"title": "x", "completed": 1}]
        for value in invalid:
            with self.subTest(value=value):
                self.assert_error("POST", "/api/tasks", 400, data=value)
        self.assertEqual(self.request("GET", "/api/tasks")[1]["count"], 0)

    def test_valid_boundaries_and_unicode(self):
        task = self.create("x" * 120, description="x" * 2000)
        self.assertEqual(len(task["description"]), 2000)
        task = self.create("Study C++ 📘", description="First line\nSecond line")
        self.assertEqual(self.request("GET", "/api/tasks/" + str(task["id"]))[1], task)

    def test_content_type_and_payload_limit(self):
        self.assert_error("POST", "/api/tasks", 415, raw=b"{}", content_type="text/plain")
        self.assert_error("POST", "/api/tasks", 413, raw=b"x" * 20000)
        self.assertEqual(self.request("POST", "/api/tasks", {"title": "Charset"},
                                      content_type="application/json; charset=utf-8")[0], 201)

    def test_patch_validation_preserves_data(self):
        task = self.create()
        path = "/api/tasks/" + str(task["id"])
        for patch in ({}, {"id": 2}, {"completed": None}, {"title": ""}):
            self.assert_error("PATCH", path, 400, data=patch)
        self.assertEqual(self.request("GET", path)[1], task)
        self.assertEqual(self.request("PATCH", path, {"title": "Renamed", "description": ""})[1]["title"],
                         "Renamed")

    def test_unknown_tasks_routes_and_id_overflow(self):
        for method in ("GET", "DELETE"):
            self.assert_error(method, "/api/tasks/999", 404)
        self.assert_error("PATCH", "/api/tasks/999", 404, data={"completed": True})
        for path in ("/missing", "/api/tasks/0", "/api/tasks/-1", "/api/tasks/abc"):
            self.assert_error("GET", path, 404)
        self.assert_error("GET", "/api/tasks/999999999999999999999999999999", 400)

    def test_invalid_query_parameters(self):
        for query in ("completed=1", "completed=", "limit=0", "limit=101", "limit=no",
                      "offset=-1", "offset=1.5", "limit=2&limit=3", "unknown=x",
                      "offset=999999999999999999999", "limit=+2"):
            with self.subTest(query=query):
                self.assert_error("GET", "/api/tasks?" + query, 400)

    def test_sql_like_input_is_stored_as_data(self):
        title = "Robert'); DROP TABLE tasks;--"
        task = self.create(title)
        self.assertEqual(self.request("GET", "/api/tasks/" + str(task["id"]))[1]["title"], title)
        self.create("Table still exists")

    def test_concurrent_creates_and_partial_updates(self):
        with ThreadPoolExecutor(max_workers=8) as executor:
            tasks = list(executor.map(lambda i: self.create("Task " + str(i)), range(16)))
            self.assertEqual(len({task["id"] for task in tasks}), 16)
            path = "/api/tasks/" + str(tasks[0]["id"])
            patches = [{"title": "Concurrent title"}, {"description": "Concurrent description"}]
            results = list(executor.map(lambda patch: self.request("PATCH", path, patch), patches))
        self.assertTrue(all(result[0] == 200 for result in results))
        final = self.request("GET", path)[1]
        self.assertEqual(final["title"], "Concurrent title")
        self.assertEqual(final["description"], "Concurrent description")

    def test_data_survives_server_restart(self):
        task = self.create("Persistent task", completed=True)
        self.stop_server()
        self.start_server()
        self.assertEqual(self.request("GET", "/api/tasks/" + str(task["id"]))[1], task)
        self.assertGreater(self.create("Next task")["id"], task["id"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
