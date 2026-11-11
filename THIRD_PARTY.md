# Third-party dependencies

The project downloads these official single-header releases during `make`. They are cached locally in `.deps/` and are not committed. Each header retains its upstream copyright and MIT license notice. `bootstrap.py` verifies the SHA-256 hashes before use.

| Library | Version | Source | SHA-256 |
| --- | --- | --- | --- |
| cpp-httplib | v0.65.0 | [Official header](https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.65.0/httplib.h) · [MIT license](https://github.com/yhirose/cpp-httplib/blob/v0.65.0/LICENSE) | `17d85dcf129d3cc67eefba846608016f43882c9de7fae811a930f9736a10eeaa` |
| JSON for Modern C++ | v3.12.0 | [Official header](https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp) · [MIT license](https://github.com/nlohmann/json/blob/v3.12.0/LICENSE.MIT) | `aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63` |

SQLite is linked from the host system. SQLite is in the [public domain](https://www.sqlite.org/copyright.html). Python is used for setup and tests; it is not needed to run the compiled API.
