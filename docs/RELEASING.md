# Release and checksum verification

## Versioning and ABI

- Package version: `0.9.0` (`project(QuirewiseJxl VERSION 0.9.0)` in
  `CMakeLists.txt`, `QUIREWISE_JXL_VERSION_*` in the public header).
- ABI version: `QWJXL_ABI_VERSION` / `qwjxl_abi_version()`; bump only for
  ABI-incompatible changes to the public declarations.
- The CMake package version file uses `SameMajorVersion` compatibility.
- Platform tag for local packages: `<os>-<arch>`, for example `windows-x64`,
  `linux-x64`, `macos-x64`.

## Six release classes

`scripts/make_release.py` produces and verifies the six release classes from
one local run:

1. **Source archive** — `quirewise-jxl-<version>-src.tar.gz` from
   `git archive HEAD` (clean working tree required; deterministic for the
   committed tree).
2. **Static archive** — `quirewise-jxl-<version>-<platform>-static.tar.gz`
   and `.zip`.
3. **Shared archive** — `quirewise-jxl-<version>-<platform>-shared.tar.gz`
   and `.zip`.
4. **Public header** — `include/quirewise/jxl/jxl.h` inside the static/shared
   archives.
5. **CMake install package** — `lib/cmake/QuirewiseJxl/` (`QuirewiseJxlConfig`,
   `QuirewiseJxlConfigVersion`, exported `Quirewise::Jxl` target) and the
   library/tool/docs inside the static/shared archives.
6. **Checksum file** — `SHA256SUMS` covering every archive (standard
   `sha256sum` format).

The static and shared archives are the installed package tree (`include/`,
`lib/`, `bin/`, `share/doc/`), including `README.md`, `CHANGELOG.md`,
`LICENSE`, `SECURITY.md`, `DEPENDENCIES.md` and the `docs/` capability matrix,
extension backlog and migration notes. They contain no internal tooling
markers or absolute host paths; the verifier screens every member.

## Building a release

```sh
python scripts/make_release.py --generator Ninja --cc gcc \
  --work <work-dir> --dist <dist-dir>
```

The script configures, builds, runs CTest (4/4) and installs the static and
shared packages into separate clean work prefixes, archives both install trees
as `.tar.gz` and `.zip`, creates the source archive, writes `SHA256SUMS` and
self-verifies. `--dist` and `--work` must be outside the tracked source tree
(or in ignored directories); the default is `dist/` and `build/release/` under
the repository.

## Verification and tamper rejection

```sh
python scripts/make_release.py --verify <dist-dir>
```

`--verify` checks that:

- `SHA256SUMS` exists, is well-formed, lists exactly the files in the
  directory (no missing/unexpected entries), and every SHA-256 matches;
- every archive's members contain no internal tooling paths, no absolute host
  paths and no forbidden local internal markers;
- text members are UTF-8 without BOM and use LF line endings.

Exit code 0 means every archive is `OK`. Changing one byte in any archive (or
its `SHA256SUMS` entry) makes `--verify` exit 1 with `CHECKSUM MISMATCH`;
extra or missing archives also fail.

## Reproducing from the source archive

Extract `quirewise-jxl-<version>-src.tar.gz` into an empty directory and run
the normal build:

```sh
tar -xzf quirewise-jxl-0.9.0-src.tar.gz
cd quirewise-jxl-0.9.0
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix ../install
```

## Consuming the extracted archives

Extract a static or shared archive into an empty prefix and point a consumer
at it with `CMAKE_PREFIX_PATH`:

```sh
unzip quirewise-jxl-0.9.0-windows-x64-static.zip -d prefix-static
cmake -S consumer -B consumer/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PWD/prefix-static"
cmake --build consumer/build
```

For the shared archive, make the extracted `bin/` directory available on the
runtime library search path (for example `PATH` on Windows). The consumer
uses only the public header and `find_package(QuirewiseJxl 0.9 CONFIG REQUIRED)`
with `Quirewise::Jxl`.

## Local verification record

The local 0.9.0 release run and its SHA-256 values are recorded in the release
verification records (`dist/SHA256SUMS` copy and logs). Release archives are
built artifacts and are not committed to the repository; the script and this
document are the rebuildable definition. Archives use fixed timestamps and
normalized LF text, and `jxltool.exe`/`libquirewise_jxl.dll` are linked
without PE build timestamps whenever the active linker accepts the flag
(CMake `CheckLinkerFlag`: `-Wl,--no-insert-timestamp` on MinGW GCC,
`/Brepro` on MSVC; Zig CC and other linkers that reject it build without
it), so rebuilding the same clean commit with the same toolchain reproduces
the archives byte-for-byte; `SHA256SUMS` seals each produced package and is
authoritative for that package.

`SHA256SUMS` is generated from the actual files in each release directory, so
it cannot drift from the packaged contents. Do not commit generated release
directories to the source repository.
