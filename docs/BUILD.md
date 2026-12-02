# Building adf2dms

Run commands from the repository root.

## Native Linux (including WSL)

Install a C99 compiler, CMake 3.16 or later and Make (on Debian/Ubuntu:
`sudo apt install build-essential cmake`). No PowerShell or Windows binaries
are needed to compile or run the encoder.

```sh
cmake -S . -B build/linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --parallel
./build/linux/adf2dms --help
./build/linux/adf2dms --mode quick disk.adf disk.dms
```

The help banner identifies the compiler, compiler version, Linux architecture,
version and build number. CMake reads `version.psd1` without modifying it or
using the Windows generated header. The date is the UTC configure date. Linux
builds are not packaged. To build with Clang, configure a fresh directory:

```sh
CC=clang cmake -S . -B build/linux-clang -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux-clang --parallel
```

To verify a conversion, use a throwaway directory and the `xdms` package:

```sh
mkdir -p build/linux/check
./build/linux/adf2dms tests_e2e/fixtures/adf/pw12.adf build/linux/check/packed.dms
(cd build/linux/check && xdms u packed.dms)
cmp tests_e2e/fixtures/adf/pw12.adf build/linux/check/packed.adf
```

## Windows build contract

`.\build.ps1` defaults to a TCC Win64 development build at `build\adf2dms.exe`.

Parameters, in order:

| Parameter | Values | Default |
|---|---|---|
| `BuildType` | `dev`, `release`, `memwatch`, `unit`, `asan` | `dev` |
| `Compiler` | `TCC`, `clang` | `TCC` |
| `Arch` | `win32`, `win64` | `win64` |
| `Optimization` | `native`, `sse2`, `sse42`, `avx2` | `native` |
| `Toolchain` | `msvc`, `mingw-ucrt`, `mingw-msvcrt` | `mingw-ucrt` |
| `MsvcRuntime` | `static`, `dynamic` | `static` |
| `Upx` | `no`, `yes` | `no` |
| `OutputPath` | executable path, relative to the repository or absolute | build-dependent |

Clang honors the architecture and CPU profile for every build type; Win64
`sse2`, `sse42`, and `avx2` target x86-64, x86-64-v2, and x86-64-v3 respectively.
TCC supports both architectures, but only `native`, meaning its normal baseline
(not host CPU tuning). `Toolchain` is ignored for TCC. Neither release nor
memwatch changes the compiler selection.

Clang uses LLD. MSVC builds explicitly select `-fms-runtime-lib=static` or
`-fms-runtime-lib=dll`; `MsvcRuntime dynamic` is invalid for other configurations.
The usage banner reports compiler, optimization, ABI, and CRT information.

```powershell
.\build.ps1 -BuildType release -Compiler TCC
.\build.ps1 -BuildType release -Compiler clang -Arch win32 -Optimization sse2
.\build.ps1 -Compiler clang -Toolchain msvc -MsvcRuntime dynamic
.\build.ps1 -BuildType memwatch -Compiler TCC
.\build.ps1 -BuildType asan -Compiler clang
```

ASan requires Clang, real sanitizer runtime files, and `Upx no`. The matching
architecture's sanitizer DLL and available MinGW C++/unwind dependencies are
staged beside the executable. Memwatch uses the existing bundled leak tracker.
`unit` fails explicitly because this repository has no unit suite; use
`.\e2e-test.cmd` for the existing roundtrip E2E suite.

`Upx yes` requires `build\upx.exe`, checks compression success, and creates a
companion `-upx.exe`, preserving the original. Direct script calls default to
`Upx=no`; the VS Code **Release** task explicitly enables it.
Windows builds reserve a build number in `version.psd1` and generate
`src\adf2dms_build_info.h` with that identity and the current date.

Only Windows release builds embed `resources\icon.ico` and version information,
for both TCC and Clang, before UPX compression. The post-link step uses native
Windows APIs through PowerShell `Add-Type`; no separate resource editor is needed.

## Compiler paths and VS Code

Compiler distributions: [LLVM/MSVC](https://github.com/llvm/llvm-project/releases)
and [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases).

Use **Configure: Compiler paths** or:

```powershell
.\configure-compiler-path.ps1 -CompilerTarget mingw-ucrt -CompilerPath C:\llvm-mingw\bin\clang.exe
```

Targets `msvc`, `mingw-ucrt`, `mingw-msvcrt`, `tcc-x86`, and `tcc-x64` save
`CLANG_MSVC`, `CLANG_MINGW_UCRT`, `CLANG_MINGW_MSVCRT`, `TCC_X86`, and `TCC_X64`
respectively. Builds read the process variable first, then the saved user value.
A newly saved path is usable immediately if the process variable is unset;
an older process value still takes precedence until cleared or VS Code restarts.
An explicitly invalid path fails rather than falling back. MinGW requires its
matching configured variable (the GNU triple alone does not identify its CRT);
MSVC may use PATH, with target validation. TCC requires its matching variable.

VS Code tasks use `Build: <compiler> (<type>)`; the default is **Build: tcc (dev)**.
Other common tasks are **Release**, **Format: clang-format**, and **Test: E2E**.
The interactive Windows **Build** task prompts for all eight common parameters; an empty
output path uses the profile default. Paths are passed as environment data rather
than interpolated into PowerShell source. **Release** runs with `-Upx yes` and
creates four original and four compressed executables. It prompts separately for
E2E mode (`none`, `smoke`, or `full`; default `smoke`) and the Windows Sandbox
smoke test (`no` or `yes`; default `no`).

## Release bundle

```powershell
.\release.ps1                              # OutputPath=dist, Upx=no
.\release.ps1 -Upx yes -OutputPath dist
.\release.ps1 -RunReleaseTests              # Also smoke-test the baseline ZIP in Windows Sandbox
```

`release.ps1` builds exactly four
Clang/MinGW release variants using `-O3 -flto`, with UCRT for Win64 and MSVCRT
for Win32. Configure both `CLANG_MINGW_UCRT` and `CLANG_MINGW_MSVCRT`:

| File | Architecture / CPU |
|---|---|
| `adf2dms.exe` | Win64 / SSE2 (recommended, Windows 10+) |
| `adf2dms-win32.exe` | Win32 / SSE2 / MSVCRT |
| `adf2dms-sse42.exe` | Win64 / SSE4.2 |
| `adf2dms-avx2.exe` | Win64 / AVX2 |

Before packaging, `-E2E smoke` runs the GitHub checkout's E2E suite and
`-E2E full` runs the private checkout's suite. With the parallel
`github\adf2dms` and `private\adf2dms` layout, the selected checkout supplies
only tests and fixtures: both modes test the freshly built Win64/SSE2 release
executable that goes into the baseline ZIP. Run **Release** from the GitHub
checkout to build and package only public sources. Outside that layout, `smoke`
uses the local suite; `full` requires the private checkout. Omitting `-E2E` on the
command line retains the local-suite behavior. `-E2E none` skips the E2E suite.
Regardless of mode, every release variant receives a usage smoke check; the
recommended asset also converts
a blank ADF. The bundle includes `LICENSE`, `THIRD-PARTY-NOTICES.md`,
`releases.md`, and `SHA256SUMS.txt` for the generated executables.
Only known obsolete bundle filenames are removed, never arbitrary output
directory contents. Machine-specific, MSVC, MSVCRT, and TCC variants are not
published by this script.

### Windows Sandbox release smoke test

With Windows Sandbox enabled on the host, `-RunReleaseTests` tests the freshly
packaged baseline Win64 / SSE2 ZIP (`dist\adf2dms-<build_number>.zip`) before
writing `SHA256SUMS.txt`. It tests the non-UPX ZIP even with `-Upx yes` and is
independent of the selected E2E mode. The guest converts a
synthetic blank 880 KiB ADF and checks the DMS archive header, all 80 cylinder
records, and their CRCs. No external fixtures are needed. A smoke-test failure
aborts the release before the checksum file is written.

To smoke-test an existing baseline ZIP without rebuilding (replace `123` with
its build number):

```powershell
.\scripts\invoke-sandbox-smoke.ps1 `
  -PackagePath (Resolve-Path .\dist\adf2dms-123.zip).Path `
  -TestScript (Resolve-Path .\scripts\test-sandbox-release.ps1).Path
```

### Version metadata and repackaging

[`version.psd1`](../version.psd1) stores the version and build number. Linux
builds leave the counter unchanged. A Windows release reserves one build number
for all release variants and UPX copies. Failed
builds restore the metadata and generated headers; do not edit those headers.

[`release-packages.psd1`](../release-packages.psd1) defines ZIP contents. To
repackage staged files without rebuilding or advancing the counter, run
`.\scripts\package-release.ps1 -SourcePath dist -BuildNumber <number> [-IncludeUpx]`.

## Testing

Run `.\e2e-test.cmd` from the repository root, or `.\e2e-test.cmd -k heavy1` to
filter cases. The suite prepares a local pytest environment and compares ADF
checksums after a DMS roundtrip with xDMS. See the [E2E guide](../tests_e2e/README.md).

Use the PowerShell scripts `scripts\test-version.ps1`,
`scripts\test-release-counter.ps1`, and `scripts\test-windows-resources.ps1`
for build counter, resource metadata, and rollback regression checks.
