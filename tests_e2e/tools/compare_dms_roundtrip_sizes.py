from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import os
import statistics
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_INPUT = REPO_ROOT / "tests_e2e" / "fixtures"
DEFAULT_ADF2DMS_EXE = REPO_ROOT / "build" / "adf2dms.exe"
DEFAULT_XDMS_EXE = REPO_ROOT / "tests_e2e" / "tools" / "xdms_x64_1.3.3.exe"

DMS_MAGIC = b"DMS!"
DMS_FILE_HEADER_LENGTH = 56
DMS_INFO_HEADER_LENGTH = 50
INFO_BITS_NOZERO = 1
KNOWN_MODES = ("nocomp", "simple", "quick", "medium", "deep", "heavy1", "heavy2")


def default_jobs() -> int:
    return 1


@dataclass(frozen=True)
class DmsHeader:
    info_bits: int


@dataclass(frozen=True)
class SizeRow:
    name: str
    mode: str
    original_size: int
    repacked_size: int
    unpack_seconds: float
    pack_seconds: float

    @property
    def delta(self) -> int:
        return self.repacked_size - self.original_size

    @property
    def total_seconds(self) -> float:
        return self.unpack_seconds + self.pack_seconds


@dataclass(frozen=True)
class CompareConfig:
    adf2dms_exe: Path
    xdms_exe: Path
    temp_root: Path


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Roundtrip DMS files through xdms/adf2dms and compare sizes."
    )
    parser.add_argument(
        "paths",
        nargs="*",
        type=Path,
        help=(
            "DMS files or directories to scan recursively. "
            f"Defaults to {DEFAULT_INPUT}"
        ),
    )
    parser.add_argument(
        "--adf2dms-exe",
        type=Path,
        default=DEFAULT_ADF2DMS_EXE,
        help=f"Path to adf2dms executable (default: {DEFAULT_ADF2DMS_EXE})",
    )
    parser.add_argument(
        "--xdms-exe",
        type=Path,
        default=DEFAULT_XDMS_EXE,
        help=f"Path to xdms executable (default: {DEFAULT_XDMS_EXE})",
    )
    parser.add_argument(
        "--sort",
        choices=("delta", "name"),
        default="delta",
        help="Sort output by delta or name (default: delta)",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=default_jobs(),
        help=(
            "Number of worker processes to use "
            f"(default: {default_jobs()})"
        ),
    )
    return parser.parse_args()


def iter_dms_files(paths: list[Path]) -> list[Path]:
    result: list[Path] = []

    for path in paths or [DEFAULT_INPUT]:
        if not path.exists():
            raise FileNotFoundError(f"Path does not exist: {path}")

        if path.is_file():
            if path.suffix.lower() == ".dms":
                result.append(path)
            continue

        for candidate in sorted(path.rglob("*.dms")):
            if candidate.is_file():
                result.append(candidate)

    return sorted(set(candidate.resolve() for candidate in result))


def infer_mode_from_name(path: Path) -> str:
    name = path.stem.lower()
    for mode in KNOWN_MODES:
        if mode in name:
            return mode
    return "heavy2"


def parse_dms_header(path: Path) -> DmsHeader:
    raw = path.read_bytes()
    if len(raw) < DMS_FILE_HEADER_LENGTH:
        raise ValueError(f"{path} is shorter than a DMS file header")
    if raw[:4] != DMS_MAGIC:
        raise ValueError(f"{path} does not start with DMS! magic")

    info = raw[4 : 4 + DMS_INFO_HEADER_LENGTH]
    info_bits = int.from_bytes(info[4:8], byteorder="big")
    return DmsHeader(info_bits=info_bits)


def unpack_dms_to_adf(xdms_exe: Path, source_dms: Path, work_dir: Path) -> tuple[Path, float]:
    started_at = time.perf_counter()
    subprocess.run(
        [str(xdms_exe), "u", str(source_dms)],
        cwd=work_dir,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    elapsed_seconds = time.perf_counter() - started_at

    output_adf = work_dir / f"{source_dms.stem}.adf"
    if not output_adf.exists():
        raise FileNotFoundError(f"xdms did not produce {output_adf}")

    return output_adf, elapsed_seconds


def pack_adf_to_dms(
    adf2dms_exe: Path,
    source_adf: Path,
    output_dms: Path,
    mode: str,
    *,
    nozero: bool,
) -> float:
    command = [str(adf2dms_exe), "--mode", mode]
    if not nozero:
        command.append("--bam")
    command.extend([str(source_adf), str(output_dms)])

    started_at = time.perf_counter()
    subprocess.run(
        command,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    elapsed_seconds = time.perf_counter() - started_at

    if not output_dms.exists():
        raise FileNotFoundError(f"adf2dms did not produce {output_dms}")

    return elapsed_seconds


def normalized_jobs(requested_jobs: int, file_count: int) -> int:
    if requested_jobs <= 0:
        raise ValueError("--jobs must be greater than zero")
    return max(1, min(requested_jobs, file_count))


def build_size_row(
    index: int,
    source_dms: Path,
    *,
    config: CompareConfig,
) -> SizeRow:
    header = parse_dms_header(source_dms)
    mode = infer_mode_from_name(source_dms)
    nozero = (header.info_bits & INFO_BITS_NOZERO) != 0
    work_dir = config.temp_root / f"item-{index:03d}"
    work_dir.mkdir(parents=True, exist_ok=True)

    unpacked_adf, unpack_seconds = unpack_dms_to_adf(
        config.xdms_exe, source_dms, work_dir
    )
    repacked_dms = work_dir / f"{source_dms.stem}.repacked.dms"
    pack_seconds = pack_adf_to_dms(
        config.adf2dms_exe,
        unpacked_adf,
        repacked_dms,
        mode,
        nozero=nozero,
    )

    return SizeRow(
        name=source_dms.name,
        mode=mode,
        original_size=source_dms.stat().st_size,
        repacked_size=repacked_dms.stat().st_size,
        unpack_seconds=unpack_seconds,
        pack_seconds=pack_seconds,
    )


def build_size_rows(
    dms_paths: list[Path],
    adf2dms_exe: Path,
    xdms_exe: Path,
    *,
    jobs: int,
) -> list[SizeRow]:
    rows: list[SizeRow] = []

    with TemporaryDirectory(prefix="dms-roundtrip-") as temp_dir:
        config = CompareConfig(
            adf2dms_exe=adf2dms_exe,
            xdms_exe=xdms_exe,
            temp_root=Path(temp_dir),
        )

        if jobs == 1:
            for index, source_dms in enumerate(dms_paths):
                rows.append(build_size_row(index, source_dms, config=config))
            return rows

        with ProcessPoolExecutor(max_workers=jobs) as executor:
            futures = {
                executor.submit(build_size_row, index, source_dms, config=config): index
                for index, source_dms in enumerate(dms_paths)
            }

            for future in as_completed(futures):
                rows.append(future.result())

    return rows


def format_delta(delta: int) -> str:
    return f"{delta:+d}"


def format_duration_ms(seconds: float) -> str:
    return f"{seconds * 1000:.1f}"


def print_table(rows: list[SizeRow]) -> None:
    name_width = max(len("name"), *(len(row.name) for row in rows))
    mode_width = max(len("mode"), *(len(row.mode) for row in rows))
    original_width = max(len("original"), *(len(str(row.original_size)) for row in rows))
    repacked_width = max(len("new"), *(len(str(row.repacked_size)) for row in rows))
    delta_width = max(len("delta"), *(len(format_delta(row.delta)) for row in rows))
    unpack_width = max(
        len("unpack_ms"), *(len(format_duration_ms(row.unpack_seconds)) for row in rows)
    )
    pack_width = max(
        len("pack_ms"), *(len(format_duration_ms(row.pack_seconds)) for row in rows)
    )
    total_width = max(
        len("total_ms"), *(len(format_duration_ms(row.total_seconds)) for row in rows)
    )

    header = (
        f"{'name':<{name_width}}  "
        f"{'mode':<{mode_width}}  "
        f"{'original':>{original_width}}  "
        f"{'new':>{repacked_width}}  "
        f"{'delta':>{delta_width}}  "
        f"{'unpack_ms':>{unpack_width}}  "
        f"{'pack_ms':>{pack_width}}  "
        f"{'total_ms':>{total_width}}"
    )
    print(header)
    print("-" * len(header))

    for row in rows:
        print(
            f"{row.name:<{name_width}}  "
            f"{row.mode:<{mode_width}}  "
            f"{row.original_size:>{original_width}}  "
            f"{row.repacked_size:>{repacked_width}}  "
            f"{format_delta(row.delta):>{delta_width}}  "
            f"{format_duration_ms(row.unpack_seconds):>{unpack_width}}  "
            f"{format_duration_ms(row.pack_seconds):>{pack_width}}  "
            f"{format_duration_ms(row.total_seconds):>{total_width}}"
        )


def print_summary(rows: list[SizeRow]) -> None:
    positive = sum(1 for row in rows if row.delta > 0)
    equal = sum(1 for row in rows if row.delta == 0)
    negative = sum(1 for row in rows if row.delta < 0)
    total_unpack_seconds = sum(row.unpack_seconds for row in rows)
    total_pack_seconds = sum(row.pack_seconds for row in rows)
    total_seconds = total_unpack_seconds + total_pack_seconds
    average_positive_size = sum(row.delta for row in rows if row.delta > 0) / positive if positive else 0
    heavy_rows = [row for row in rows if row.mode.startswith("heavy")]
    heavy_delta_mean = sum(row.delta for row in heavy_rows) / len(heavy_rows) if heavy_rows else 0
    heavy_delta_median = statistics.median(row.delta for row in heavy_rows) if heavy_rows else 0

    print()
    print(
        f"SUMMARY  positive={positive}  equal={equal}  "
        f"negative={negative}  total={len(rows)}"
    )
    print(
        f"TIMING   unpack_ms_total={format_duration_ms(total_unpack_seconds)}  "
        f"pack_ms_total={format_duration_ms(total_pack_seconds)}  "
        f"total_ms={format_duration_ms(total_seconds)}"
    )
    print(
        f"AVERAGE  unpack_ms={format_duration_ms(total_unpack_seconds / len(rows))}  "
        f"pack_ms={format_duration_ms(total_pack_seconds / len(rows))}  "
        f"total_ms={format_duration_ms(total_seconds / len(rows))} "
        f"positive_size={format_delta(int(average_positive_size))}"
    )
    print(
        f"HEAVY    count={len(heavy_rows)}  "
        f"delta_avg={heavy_delta_mean:+.2f}  "
        f"delta_median={heavy_delta_median:+.2f}"
    )


def validate_tools(adf2dms_exe: Path, xdms_exe: Path) -> None:
    if not adf2dms_exe.is_file():
        raise FileNotFoundError(f"adf2dms executable not found: {adf2dms_exe}")
    if not xdms_exe.is_file():
        raise FileNotFoundError(f"xdms executable not found: {xdms_exe}")


def main() -> int:
    args = parse_args()

    try:
        validate_tools(args.adf2dms_exe, args.xdms_exe)
        dms_paths = iter_dms_files(args.paths)
        if not dms_paths:
            print("No .dms files found.", file=sys.stderr)
            return 1

        jobs = normalized_jobs(args.jobs, len(dms_paths))
        rows = build_size_rows(
            dms_paths,
            args.adf2dms_exe,
            args.xdms_exe,
            jobs=jobs,
        )
        if args.sort == "name":
            rows.sort(key=lambda row: row.name.lower())
        else:
            rows.sort(key=lambda row: (row.delta, row.name.lower()), reverse=True)

        print_table(rows)
        print_summary(rows)
        return 0
    except subprocess.CalledProcessError as error:
        if error.stdout:
            print(error.stdout, file=sys.stderr, end="")
        if error.stderr:
            print(error.stderr, file=sys.stderr, end="")
        return error.returncode or 1
    except Exception as error:
        print(str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())