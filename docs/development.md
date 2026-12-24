# Development

How to build and test this library on a development machine. The Makefile is
the only executable contract: CI runs the same targets (`make ci-pr`, an alias
of `make verify`).

## Common commands

| Command | What it does |
| --- | --- |
| `make setup` | Configures the `dev` build in `build/dev` and lists every development tool missing from `PATH`; installs nothing |
| `make build` | Builds the library and the unit tests in `build/dev` |
| `make test` | Runs the unit tests on the plain build and on the AddressSanitizer + UndefinedBehaviorSanitizer build (`build/asan-ubsan`) |
| `make test-one TEST=<regex>` | Runs only the unit tests whose `<Suite>.<Test>` name matches the regular expression (`ctest -R`) on the `dev` build |
| `make test-install` | Installs `build/dev` into a prefix under `build/`, builds the consumer project `tests/consumer` against it with `find_package()` and runs it, and checks that `find_package()` fails without `CMAKE_PREFIX_PATH` and for a version that is not compatible; then builds the shared library and checks its SONAME and which versions a linked program starts with; CI runs it after `make verify` |
| `make verify` | Runs every lint and every test; the check to pass before opening a pull request |
| `make clean` | Removes `build/` and nothing else |

`make help` lists every target.

## Using the library from another project

`cmake --install build/dev --prefix <dir>` installs the public headers and a
CMake package into `<dir>`; another CMake project then calls
`find_package(phm_sensor_io CONFIG REQUIRED)` with `<dir>` on
`CMAKE_PREFIX_PATH` and links `phm_sensor_io::phm_sensor_io`, as
[`tests/consumer/`](../tests/consumer/CMakeLists.txt) does. The library is
static unless it is configured with `-DBUILD_SHARED_LIBS=ON`.

### Versions and compatibility

The API and the ABI are not stable before 1.0: a 0.x minor release may change
both, for example by adding a member to a public struct.

| | 0.x | 1.0 and later |
| --- | --- | --- |
| SONAME of the shared library | `libphm_sensor_io.so.<major>.<minor>` | `libphm_sensor_io.so.<major>` |
| `find_package(phm_sensor_io <version>)` accepts | the same minor version, at or above the requested patch | the same major version, at or above the requested minor and patch |
| A patch release | keeps the API and the ABI | keeps the API and the ABI |
| A release that breaks the API or the ABI | is a new minor version | is a new major version |

- A program linked with the shared library of one 0.x minor version does not
  start when only another minor version is installed: the dynamic loader names
  the missing `libphm_sensor_io.so.0.<minor>`. Rebuild it against the new
  version. The shared libraries of several minor versions can be installed side
  by side.
- A patch release can replace the installed one without a rebuild.
- Name the minor version in `find_package()`, for example
  `find_package(phm_sensor_io 0.3 CONFIG REQUIRED)`. While the major version is
  0, `find_package(phm_sensor_io 0 CONFIG REQUIRED)` asks for 0.0 and every
  other minor version refuses it; a request without a version accepts any.
- A static build has the same `find_package()` rule. It has no SONAME, and
  nothing checks its version at run time.
- A change that breaks the ABI is never released as a patch: its commit type is
  `feat`, or carries `!`, and not `fix` alone. Review checks this (AGENTS.md,
  Code Review Rules).

Both the SONAME and the `find_package()` rule follow from the version in
`project()` in `CMakeLists.txt`, so a release needs no extra step.

## Tools

The tools and how to install them are listed in
[CONTRIBUTING.md](../CONTRIBUTING.md#getting-started). The C++ build needs a
C++20 compiler, CMake 3.28 or later, Ninja, pkg-config and the shared
libmodbus; `make lint-cpp` (part of `make lint`) also needs clang-format and
clang-tidy.

Where each version is set:

| Versions | File |
| --- | --- |
| markdownlint-cli2, yamllint, actionlint, gitleaks, lychee | `scripts/install-ci-tools.sh` (the template's installer, kept identical to upstream) |
| syft, CMake, Ninja (with the SHA-256 of the Ninja archive) | `scripts/tool-pins.extra` |
| nlohmann/json and GoogleTest (with the SHA-256 of each release archive) | `scripts/tool-pins.extra`, read by `cmake/Dependencies.cmake` |
| libmodbus, pkg-config | The distribution's packages; CI installs `CI_SYSTEM_PACKAGES` (`Makefile`) with apt-get |
| Minimum CMake, C++ standard | `CMakeLists.txt`, `CMakePresets.json` |
| Node.js | `.github/workflows/ci.yml` (`node-version`) |
| Compiler, clang-format, clang-tidy, Python 3 | The CI runner image (`ubuntu-latest` unless `CI_RUNNER_LABELS` names another) |

`make check-tool-versions` compares the pins in the first two files with the
latest upstream releases.

On Linux x86_64, `ALLOW_LOCAL_INSTALL=1 make ci-tools` installs the tools CI
installs, at the versions CI uses: actionlint, gitleaks, lychee, syft, CMake
and Ninja into `/usr/local/bin` (`INSTALL_DIR`; sudo is used when it is not
writable), markdownlint-cli2 with `npm install -g` and yamllint with pipx (or
`pip install --user` when pipx is absent). It needs `curl`, `unzip`, Node.js
and pipx or pip, and does not install the compiler, clang-format, clang-tidy,
Node.js or Python. Without `ALLOW_LOCAL_INSTALL=1` outside CI it refuses the
npm and pip installs. With its default tool list it then runs
`make ci-system-packages`, which installs `libmodbus-dev` and `pkg-config` with
apt-get, under the same `ALLOW_LOCAL_INSTALL=1` rule.

## Layout

| Path | Contents |
| --- | --- |
| `include/phm/sensor_io/` | Public headers, included as `"phm/sensor_io/<name>.hpp"` |
| `src/` | Library sources and private headers; CMake target `phm_sensor_io`, alias `phm_sensor_io::phm_sensor_io` |
| `tests/unit/` | GoogleTest unit tests, one executable per test file |
| `tests/support/` | Test support, not installed: the simulated Modbus RTU slave (a pseudo-terminal pair served by its own thread) and access to the fixtures |
| `tests/simulator/` | The simulated slave as a standalone process driven by a scenario file ([simulator.md](simulator.md)); not installed |
| `tests/fixtures/` | Configuration documents and Modbus RTU frames the tests read; every value in them is invented |
| `tests/consumer/` | A separate CMake project that builds against the installed package (`make test-install`) |
| `cmake/` | Warning flags, sanitizer flags, the dependencies (libmodbus through pkg-config, the pinned nlohmann/json and GoogleTest) and the template of the installed package configuration file |
| `CMakePresets.json` | Build presets `dev` and `asan-ubsan`, each building into `build/<preset>` |

The C++ namespace is `phm::sensor_io`. CMake options start with
`PHM_SENSOR_IO_`.

## Troubleshooting

| Symptom | Cause and fix |
| --- | --- |
| The first `make configure` (or `make setup`, `make build`) fails while downloading GoogleTest | Each new build tree downloads the GoogleTest release archive from github.com and checks its SHA-256. Run it with network access once per build tree; `make clean` removes a half-configured tree. A GoogleTest installed at exactly the pinned version is used instead when CMake finds it, except in `build/asan-ubsan`, which always builds it from source |
| `make lint-cpp` prints `install: brew install llvm` on Linux | The hint names Homebrew; on Ubuntu, `sudo apt-get install clang-format clang-tidy` provides both |
| `npm install -g` fails with `EACCES` during `make ci-tools` | Node.js is installed in a directory the user cannot write. Use a Node.js installed in the home directory (a nodejs.org archive unpacked there, or a Node version manager) |
| The configure fails with `None of the required 'libmodbus' found` | pkg-config cannot find libmodbus. Install `libmodbus-dev` and `pkg-config` (Ubuntu) or `libmodbus` and `pkg-config` (Homebrew). A configure that finds only a static `libmodbus.a` fails on purpose: libmodbus must be linked dynamically |
| `make lint-licenses` (part of `make lint` and `make verify`) fails without network access | syft looks licences up in the package registries; run it with network access |
