# adf2dms

![adf2dms](logo.jpg)

Convert Amiga floppy disk images from ADF to DMS (DiskMasher) format. Choose
from seven compression modes or benchmark them without writing an archive.
You can also attach a `FILE_ID.DIZ` description or a banner to the output.

![Language: C](https://img.shields.io/badge/C-00599C?style=flat-square&logo=c&logoColor=white) [![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32?style=flat-square)](LICENSE) [![Windows binaries, Linux source](https://img.shields.io/badge/Windows%20binaries%20%7C%20Linux%20source-555555?style=flat-square)](docs/BUILD.md)

## Features

- Multiple compression modes with varying speed/ratio tradeoffs.
- Optional AmigaDOS bitmap-based empty-cylinder handling.
- Support for attaching `FILE_ID.DIZ` and banner files as special tracks.
- Verbose output mode for detailed per-cylinder statistics.
- Benchmark mode to compare all compression modes without writing files.

Supported compression modes:

- `nocomp` (no compression, just wrapping ADF data in DMS format)
- `simple` (basic RLE compression)
- `quick` (RLE + LZ with 256-byte dictionary)
- `medium` (RLE + LZ (table-coded) with 16 KB dictionary)
- `deep` (RLE + dynamic Huffman + LZ with 32 KB dictionary)
- `heavy1` (Lempel-Ziv-Huffman with 4 KB dictionary)
- `heavy2` (Lempel-Ziv-Huffman with 8 KB dictionary, default)

## Usage

```
adf2dms [--mode nocomp|simple|quick|medium|deep|heavy1|heavy2] [--bam] [--verbose] [--fileid FILE_ID.DIZ] [--banner BANNER] input.adf [output.dms]
adf2dms --benchmark [--bam] [--verbose] [--fileid FILE_ID.DIZ] [--banner BANNER] input.adf
```

### Examples

```
adf2dms.exe --mode simple disk.adf
adf2dms.exe --mode quick disk.adf quick-compressed.dms
adf2dms.exe --mode deep --bam disk.adf deep-bam.dms
adf2dms.exe --fileid FILE_ID.DIZ --banner banner.txt disk.adf disk-with-extra-files.dms
adf2dms.exe --verbose disk.adf
adf2dms.exe --benchmark disk.adf
```

> [!TIP]
> Use `adf2dms --benchmark disk.adf` to compare compression speed and archive
> size across all modes without writing a DMS file.

### Parameters

- `--mode heavy2` is the default.
- By default, the encoder archives every cylinder exactly as stored in the source ADF.
- `--bam` enables AmigaDOS bitmap-based empty-cylinder handling and archives cylinders with no allocated blocks as empty cylinders.
- `--verbose` prints a table with one row per cylinder and columns for input size, packed size, mode, flags, and RLE size.
  - Flags meaning:
    -  `C` = compressed block, 
    -  `T` = HEAVY tree stored in the block, 
    -  `R` = HEAVY compressed the RLE-preprocessed data, 
    -  `-` = flag not set.
- `--benchmark` runs all compression modes, prints final archive size and execution time, and does not write a DMS file.
- `--fileid` attaches a `FILE_ID.DIZ` file as special track `80`.
- `--banner` attaches a banner file as special track `0xffff`.

## Screenshots

![adf2dms command-line help](docs/screenshots/adf2dms.webp)

*&#128247; Command-line help*

## Notes

Prebuilt packages are available for Windows. See the [build and test guide](docs/BUILD.md)
for source builds on Windows and Linux, including WSL.

> [!NOTE]
> The compressed stream can differ from the original DiskMasher output.
> The test suite verifies that xDMS can unpack the resulting archives back
> to the original ADF data. Other DMS unpackers are expected to work but
> are not covered by these tests.

## References

- [Original Python implementation](https://github.com/dlitz/adf2dms) by Darsey Litzenberger (dlitz), which inspired this project.
- [Disk Masher System format overview](http://fileformats.archiveteam.org/wiki/Disk_Masher_System).
- [DMS format notes](http://lclevy.free.fr/amiga/DMS.txt).

## Credits & AI Disclosure

[![Polish Amiga Floppy Preservation Group](docs/userbar-blue.png)](https://www.pafpg.pl)

Vibe-coded by **ZeeWolf** <zeewolf16@gmail.com> of [Polish Amiga Floppy Preservation Group](https://www.pafpg.pl) in 2026.

LLMs used: GPT-5.3-Codex and GPT-5.4. The compression routines were created
with AI assistance by reversing the decompression logic of xDMS v1.3 by
Andre Rodrigues de la Rocha and Heikki Orsila.

## License

This project's own code is licensed under the MIT License - see the [LICENSE](LICENSE) file for details.

Bundled third-party components retain their own notices and license terms. See
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) for details.
