# End-to-End Tests

This directory contains the pytest-based end-to-end tests and helper scripts for
validating generated DMS archives against xDMS.

## Files

- `conftest.py` defines shared pytest fixtures: repository paths, fixture
  directories, collected `.dms` and `.adf` fixture lists, and paths to
  `build/adf2dms.exe` and `tools/xdms_x64_1.3.3.exe`.
- `test_examples_roundtrip.py` is the main e2e test suite. It roundtrips every
  `.dms` fixture and every `.adf` fixture, validates DMS structure and CRCs, and
  compares the final unpacked ADF MD5.
- `compare_dms_roundtrip_sizes.py` roundtrips DMS files and compares original vs
  repacked sizes and timing. It is useful for compression ratio and runtime
  regression checks.
- `roundtrip_directory.py` roundtrips all `.adf` and `.dms` files in a selected
  directory, optionally recursively, and reports per-file success, size deltas,
  and timings.
- `scan_dms_compression.py` scans DMS files and prints the compression mode from
  each file header.
- `fixtures/` stores the input `.dms` and `.adf` fixtures consumed by the e2e
  tests. Discovery is recursive, including subdirectories. Put your own `.adf`
  or `.dms` files in `fixtures/adf` or `fixtures/dms` to extend the suite.
- `tools/` stores test-only helper binaries, currently the xDMS executable used
  to unpack DMS archives during validation.

## What is tested

| Tests | What they check |
|---|---|
| 1 | The DMS fixture set is present. |
| 1 | Running `adf2dms.exe` without arguments prints the usage text only: exit code 0, no `Error:` line, nothing on stderr. |
| 1 | `adf2dms.exe disk.adf` derives `disk.dms` next to the input, prints `Saved to ...`, and uses the default `heavy2` mode. |
| one per `.dms` fixture | DMS roundtrip: the archive is unpacked to an ADF with xDMS and repacked with adf2dms in the mode named in the file name (default `heavy2`), keeping the original no-zero flag. The new archive must have a valid structure (track range, unpacked size, compression mode, machine CPU, cylinder count), match the original's metadata and layout, and carry valid CRC fields. xDMS then unpacks the new archive and the ADF MD5 must equal the original's. |
| one per `.adf` fixture | ADF roundtrip: adf2dms packs the ADF (default `heavy2`), the archive structure and CRC fields are validated, xDMS unpacks it, and the ADF MD5 must equal the source's. |

The mode is taken from the fixture file name (`nocomp`, `simple`, `quick`,
`medium`, `deep`, `heavy1`, `heavy2`); a name containing `bam` disables the
no-zero flag.

## Running

From the repository root:

```cmd
e2e-test.cmd
```

The root script creates or updates `.venv` when needed, installs
`requirements-dev.txt`, and runs pytest against this checkout's fixtures.
To test an existing executable without building a local one, pass `--exe PATH`
as the first option (quote paths containing spaces):

```cmd
e2e-test.cmd --exe "D:\path to checkout\build\adf2dms.exe"
```