# Third-Party Notices

This repository references the following third-party components.
They retain their own copyright notices and license terms.

## MEMWATCH

- Not redistributed with the project: `src/memwatch.c` and `src/memwatch.h`
  are placeholders unless you replace them with the original files.
- Author: Johan Lindh
- License notice in the original source: GNU General Public License, version 2 or later
- Source: <https://github.com/linkdata/memwatch>
- Use: optional `memwatch` build target only; download the two files into
  `src/` to use it. Binaries from the `dev` and `release` builds do not
  contain MEMWATCH.

## xDMS

- File: `tests_e2e/tools/xdms_x64_1.3.3.exe`
- Project: xDMS v1.3 Portable DMS archive unpacker
- Authors credited by xDMS: Andre Rodrigues de la Rocha and Heikki Orsila
- Use: end-to-end test tool for unpacking DMS archives; it is not part of adf2dms.
  The compression routines of adf2dms were written by reversing the logic of its
  decompression routines (see the README).
