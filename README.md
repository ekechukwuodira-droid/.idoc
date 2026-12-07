# iDoc

iDoc is the document engine behind iWord. It provides a document model with
stories, sections, styles, numbering, tables, fields, annotations, and revisions;
transactional editing with undo and redo; pagination and typography; native and
OOXML (DOCX) persistence; display lists for rendering; and PDF export.

Hosts use it through a C++ API or through a stable C ABI
(`include/idoc/capi/idoc_capi.h`).

## Documentation

- [Architecture](docs/ARCHITECTURE.md): module layers, state ownership, and trust
  boundaries.
- [Consuming iDoc](docs/CONSUMING_IDOC.md): building against the package, C ABI
  usage, string and buffer rules, limits, and threading.
- [Security policy](SECURITY.md): what is and is not guaranteed, and how to report
  a vulnerability.

## Building

Requirements: CMake 3.20 or later, a C++17 compiler, and zstd.

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
./build/tests/iDocTests
```

Sanitizer build (recommended for changes that touch parsing or memory handling):

```sh
cmake -S . -B build-asan -DBUILD_TESTING=ON -DIDOC_SANITIZE=ON \
      -DCMAKE_CXX_COMPILER=clang++
cmake --build build-asan
ASAN_OPTIONS=detect_leaks=0 ./build-asan/tests/iDocTests
```

Fuzzers (clang only):

```sh
cmake -S . -B build-fuzz -DIDOC_BUILD_FUZZERS=ON -DCMAKE_CXX_COMPILER=clang++
cmake --build build-fuzz --target fuzz_docx fuzz_container
./build-fuzz/fuzz/fuzz_docx fuzz/seeds/docx -max_total_time=60
```

The engine core, the C ABI bridge, and the regression suite build and run on Linux
with GCC and Clang. The DirectWrite text metrics, the platform file and recovery
code, and the Windows project files are Windows-specific. The Windows build was not
verified in the review that produced this package.

The regression checks use `assert()`. The test build keeps assertions enabled in
every configuration, and the test runner refuses to compile with `NDEBUG`.

## Repository layout

| Path | Contents |
|------|----------|
| `include/idoc/` | Umbrella header and the C ABI header |
| `modules/` | Engine modules: model, editing, resolution, typography, layout, rendering, storage, serialization, publishing |
| `NativeBridge/` | C ABI implementation |
| `tests/` | Regression suite (`iDocTests`) |
| `fuzz/` | libFuzzer harnesses, seed corpora, and the scripts that generate them |
| `docs/` | Architecture and consumer documentation |

## Status

The regression suite runs under AddressSanitizer and UndefinedBehaviorSanitizer
on Linux. Known limits are listed in the architecture document and the security
policy, including the cost of each edit and the lack of process isolation for
document parsing.

## License

iDoc is Copyright (c) 2026 Luminiz Technologies Limited and is licensed under the
Luminiz Open Enhancement Licence, version 1.0 or any later version
(`LOEL-1.0-or-later`); see `LICENSE`. Every source file carries an
`SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later` header.

You may use iDoc in programs under any licence, open or closed source, free or
paid, linked statically or dynamically. If you distribute a changed iDoc, or run
one as an online service, publish the changed iDoc's source code under the same
licence. The questions and answers at the end of `LICENSE` cover the common cases. Third-party material (hyphenation patterns,
Zstandard) is listed in `THIRD_PARTY_NOTICES.md`.

Earlier versions of iDoc, kept only in Luminiz's private repositories, carried other licence
notices; none was published. From 2026-11-29 all of iDoc is LOEL-1.0-or-later.
