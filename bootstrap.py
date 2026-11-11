"""Fetch pinned upstream headers and verify their SHA-256 digests (Python 3)."""
import hashlib
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parent
DEPENDENCIES = {
    "httplib.h": (
        "https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.65.0/httplib.h",
        "17d85dcf129d3cc67eefba846608016f43882c9de7fae811a930f9736a10eeaa",
    ),
    "json.hpp": (
        "https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp",
        "aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63",
    ),
}


def main():
    destination = ROOT / ".deps"
    destination.mkdir(exist_ok=True)
    for filename, (url, expected) in DEPENDENCIES.items():
        path = destination / filename
        if path.exists():
            data = path.read_bytes()
        else:
            print("Downloading", filename)
            with urllib.request.urlopen(url, timeout=30) as response:
                data = response.read()
        if hashlib.sha256(data).hexdigest() != expected:
            raise SystemExit("Checksum mismatch for " + filename + "; remove .deps and retry")
        path.write_bytes(data)
        print("Verified", filename)


if __name__ == "__main__":
    main()
