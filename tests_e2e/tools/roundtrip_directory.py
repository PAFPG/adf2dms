from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import hashlib
import os
import statistics
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_INPUT_DIR = REPO_ROOT / "tests_e2e" / "fixtures"
DEFAULT_MODE = "heavy2"
DEFAULT_ADF2DMS_EXE = REPO_ROOT / "build" / "adf2dms.exe"
DEFAULT_XDMS_EXE = REPO_ROOT / "tests_e2e" / "tools" / "xdms_x64_1.3.3.exe"
KNOWN_MODES = ("nocomp", "simple", "quick", "medium", "deep", "heavy1", "heavy2")
SUPPORTED_INPUT_SUFFIXES = (".adf", ".dms")
NOCOMP_DELTA_EXCLUSION_THRESHOLD = -150000


def default_jobs() -> int:
    return max(1, os.cpu_count() or 1)


@dataclass(frozen=True)
class RoundtripResult:
    source_input: Path
    source_relative_path: Path
    source_adf: Path
    generated_dms: Path | None
    unpacked_adf: Path | None
    source_dms_size: int | None
    source_size: int | None
    repacked_size: int | None
    source_md5: str | None
    unpacked_md5: str | None
    error_message: str | None = None

    @property
    def identical(self) -> bool:
        return (
            self.error_message is None
            and self.source_md5 is not None
            and self.source_md5 == self.unpacked_md5
        )

    @property
    def ok(self) -> bool:
        return self.error_message is None and self.identical

    @property
    def dms_size_delta(self) -> int | None:
        if self.source_dms_size is None or self.repacked_size is None:
            return None
        return self.repacked_size - self.source_dms_size

    @property
    def display_name(self) -> str:
        return self.source_relative_path.as_posix()


@dataclass(frozen=True)
class RoundtripConfig:
    mode: str
    adf2dms_exe: Path
    xdms_exe: Path
    temp_root: Path
    input_root: Path
    use_bam: bool


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Roundtrip ADF and DMS files from a directory through adf2dms and xdms, "
            "then verify that the unpacked ADF is byte-identical to the original ADF payload."
        )
    )
    parser.add_argument(
        "input_dir",
        nargs="?",
        type=Path,
        default=DEFAULT_INPUT_DIR,
        help=f"Directory with .adf and .dms files (default: {DEFAULT_INPUT_DIR})",
    )
    parser.add_argument(
        "--mode",
        choices=KNOWN_MODES,
        default=DEFAULT_MODE,
        help=f"Compression mode for adf2dms (default: {DEFAULT_MODE})",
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
        "--recursive",
        action="store_true",
        help="Scan the input directory recursively for .adf and .dms files.",
    )
    parser.add_argument(
        "--limit",
        type=int,
        default=None,
        help="Process at most this many files after sorting by name.",
    )
    parser.add_argument(
        "--keep-temp",
        action="store_true",
        help="Keep temporary roundtrip files for inspection.",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=default_jobs(),
        help=(
            "Number of worker processes to use "
            f"(default: logical CPU count = {default_jobs()})"
        ),
    )
    parser.add_argument(
        "--bam",
        action="store_true",
        help="Let adf2dms try AmigaDOS BAM/bitmap-based zero-cylinder skipping.",
    )
    return parser.parse_args()


def validate_tools(adf2dms_exe: Path, xdms_exe: Path) -> None:
    if not adf2dms_exe.is_file():
        raise FileNotFoundError(f"adf2dms executable not found: {adf2dms_exe}")
    if not xdms_exe.is_file():
        raise FileNotFoundError(f"xdms executable not found: {xdms_exe}")


def iter_input_files(input_dir: Path, recursive: bool, limit: int | None) -> list[Path]:
    if not input_dir.exists():
        raise FileNotFoundError(f"Input directory does not exist: {input_dir}")
    if not input_dir.is_dir():
        raise NotADirectoryError(f"Input path is not a directory: {input_dir}")

    iterator = input_dir.rglob("*") if recursive else input_dir.glob("*")
    files = sorted(
        path.resolve()
        for path in iterator
        if path.is_file() and path.suffix.lower() in SUPPORTED_INPUT_SUFFIXES
    )

    if limit is not None:
        if limit <= 0:
            return []
        files = files[:limit]

    return files


def normalized_jobs(requested_jobs: int, file_count: int) -> int:
    if requested_jobs <= 0:
        raise ValueError("--jobs must be greater than zero")
    return max(1, min(requested_jobs, file_count))


def md5sum(path: Path) -> str:
    digest = hashlib.md5()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run_command(command: list[str], *, cwd: Path | None = None) -> None:
    subprocess.run(
        command,
        cwd=cwd,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def pack_adf_to_dms(
    adf2dms_exe: Path,
    source_adf: Path,
    output_dms: Path,
    mode: str,
    *,
    use_bam: bool,
) -> None:
    command = [str(adf2dms_exe), "--mode", mode]
    if use_bam:
        command.append("--bam")
    command.extend([str(source_adf), str(output_dms)])
    run_command(command)
    if not output_dms.exists():
        raise FileNotFoundError(f"adf2dms did not produce {output_dms}")


def unpack_dms_to_adf(xdms_exe: Path, source_dms: Path, work_dir: Path) -> Path:
    run_command([str(xdms_exe), "u", str(source_dms)], cwd=work_dir)

    unpacked_adf = work_dir / f"{source_dms.stem}.adf"
    if not unpacked_adf.exists():
        raise FileNotFoundError(f"xdms did not produce {unpacked_adf}")
    return unpacked_adf


def build_work_dir(source_input: Path, temp_root: Path) -> Path:
    safe_stem = source_input.stem.replace(" ", "_")
    digest = hashlib.sha1(str(source_input).encode("utf-8")).hexdigest()[:10]
    work_dir = temp_root / f"{safe_stem}-{digest}"
    work_dir.mkdir(parents=True, exist_ok=True)
    return work_dir


def resolve_source_adf(source_input: Path, config: RoundtripConfig, work_dir: Path) -> Path:
    if source_input.suffix.lower() == ".dms":
        return unpack_dms_to_adf(config.xdms_exe, source_input, work_dir)
    return source_input


def first_difference_offset(left: Path, right: Path) -> int | None:
    chunk_size = 1024 * 1024
    offset = 0

    with left.open("rb") as left_handle, right.open("rb") as right_handle:
        while True:
            left_chunk = left_handle.read(chunk_size)
            right_chunk = right_handle.read(chunk_size)

            if left_chunk == right_chunk:
                if not left_chunk:
                    return None
                offset += len(left_chunk)
                continue

            length = min(len(left_chunk), len(right_chunk))
            for index in range(length):
                if left_chunk[index] != right_chunk[index]:
                    return offset + index

            return offset + length


def roundtrip_one(
    source_input: Path,
    *,
    config: RoundtripConfig,
) -> RoundtripResult:
    work_dir = build_work_dir(source_input, config.temp_root)
    source_relative_path = source_input.relative_to(config.input_root)
    source_adf: Path | None = None
    generated_dms: Path | None = None
    source_dms_size = source_input.stat().st_size if source_input.suffix.lower() == ".dms" else None

    try:
        source_adf = resolve_source_adf(source_input, config, work_dir)
        generated_dms = work_dir / f"{source_adf.stem}.{config.mode}.dms"

        pack_adf_to_dms(
            config.adf2dms_exe,
            source_adf,
            generated_dms,
            config.mode,
            use_bam=config.use_bam,
        )
        unpacked_adf = unpack_dms_to_adf(config.xdms_exe, generated_dms, work_dir)

        return RoundtripResult(
            source_input=source_input,
            source_relative_path=source_relative_path,
            source_adf=source_adf,
            generated_dms=generated_dms,
            unpacked_adf=unpacked_adf,
            source_dms_size=source_dms_size,
            source_size=source_adf.stat().st_size,
            repacked_size=generated_dms.stat().st_size,
            source_md5=md5sum(source_adf),
            unpacked_md5=md5sum(unpacked_adf),
        )
    except subprocess.CalledProcessError as error:
        output_parts: list[str] = []
        if error.stdout:
            output_parts.append(error.stdout.strip())
        if error.stderr:
            output_parts.append(error.stderr.strip())
        message = " | ".join(part for part in output_parts if part)
        if not message:
            message = f"Command failed with exit code {error.returncode}"

        return RoundtripResult(
            source_input=source_input,
            source_relative_path=source_relative_path,
            source_adf=source_adf or source_input,
            generated_dms=generated_dms if generated_dms and generated_dms.exists() else None,
            unpacked_adf=None,
            source_dms_size=source_dms_size,
            source_size=source_adf.stat().st_size if source_adf and source_adf.exists() else None,
            repacked_size=(
                generated_dms.stat().st_size
                if generated_dms and generated_dms.exists()
                else None
            ),
            source_md5=None,
            unpacked_md5=None,
            error_message=message,
        )
    except Exception as error:
        return RoundtripResult(
            source_input=source_input,
            source_relative_path=source_relative_path,
            source_adf=source_adf or source_input,
            generated_dms=generated_dms if generated_dms and generated_dms.exists() else None,
            unpacked_adf=None,
            source_dms_size=source_dms_size,
            source_size=source_adf.stat().st_size if source_adf and source_adf.exists() else None,
            repacked_size=(
                generated_dms.stat().st_size
                if generated_dms and generated_dms.exists()
                else None
            ),
            source_md5=None,
            unpacked_md5=None,
            error_message=str(error),
        )


def print_result(result: RoundtripResult) -> None:
    dms_comparison = ""
    if result.source_dms_size is not None:
        delta = result.dms_size_delta
        delta_text = "-" if delta is None else f"{delta:+d}"
        repacked_text = "-" if result.repacked_size is None else str(result.repacked_size)
        dms_comparison = (
            f"  SRC_DMS={result.source_dms_size}"
            f"  NEW_DMS={repacked_text}"
            f"  DELTA={delta_text}"
        )

    if result.ok:
        print(
            f"[PASS] {result.display_name}  "
            f"ADF={result.source_size}  DMS={result.repacked_size}  "
            f"MD5={result.source_md5}"
            f"{dms_comparison}"
        )
        return

    print(
        f"[FAIL] {result.display_name}  "
        f"ADF={result.source_size if result.source_size is not None else '-'}  "
        f"DMS={result.repacked_size if result.repacked_size is not None else '-'}"
        f"{dms_comparison}"
    )


def print_failure_detail(result: RoundtripResult) -> None:
    print(f"       relative path: {result.source_relative_path.as_posix()}")
    if result.error_message is not None:
        print(f"       error        : {result.error_message}")
        return

    assert result.unpacked_adf is not None
    assert result.source_md5 is not None
    assert result.unpacked_md5 is not None
    difference = first_difference_offset(result.source_adf, result.unpacked_adf)
    print(f"       input        : {result.source_input}")
    print(f"       original MD5 : {result.source_md5}")
    print(f"       unpacked MD5 : {result.unpacked_md5}")
    print(f"       unpacked ADF : {result.unpacked_adf}")
    if difference is None:
        print("       difference   : file sizes differ, but no differing byte was located")
    else:
        print(f"       difference   : first differing byte at offset {difference}")


def print_dms_size_summary(results: list[RoundtripResult]) -> None:
    comparable_results = [result for result in results if result.dms_size_delta is not None]
    if not comparable_results:
        return

    stats_results = [
        result
        for result in comparable_results
        if result.dms_size_delta is not None
        and result.dms_size_delta >= NOCOMP_DELTA_EXCLUSION_THRESHOLD
    ]
    sorted_results = sorted(
        comparable_results,
        key=lambda result: (result.dms_size_delta, result.display_name),
    )

    print()
    print("DMS SIZE DELTA SUMMARY")
    excluded_count = len(comparable_results) - len(stats_results)
    if stats_results:
        stats_deltas = [result.dms_size_delta for result in stats_results if result.dms_size_delta is not None]
        print(
            "Stats: "
            f"count={len(stats_deltas)}  "
            f"mean={statistics.mean(stats_deltas):+.2f}  "
            f"median={statistics.median(stats_deltas):+.2f}  "
            f"excluded_gt_{NOCOMP_DELTA_EXCLUSION_THRESHOLD}={excluded_count}"
        )
    else:
        print(
            "Stats: "
            "count=0  "
            "mean=n/a  "
            "median=n/a  "
            f"excluded_gt_{NOCOMP_DELTA_EXCLUSION_THRESHOLD}={excluded_count}"
        )

    def print_section(title: str, section_results: list[RoundtripResult]) -> None:
        print(title)
        for result in section_results:
            assert result.dms_size_delta is not None
            print(
                f"  {result.dms_size_delta:+8d}  "
                f"src={result.source_dms_size}  new={result.repacked_size}  "
                f"{result.display_name}"
            )

    print_section("Bottom 30:", sorted_results[:30])

    tail_results = sorted_results[-30:]
    if len(sorted_results) > 30:
        print_section("Top 30:", tail_results)


def run_roundtrips(
    input_files: list[Path],
    *,
    config: RoundtripConfig,
    jobs: int,
) -> list[RoundtripResult]:
    results: list[RoundtripResult] = []

    if jobs == 1:
        for completed_count, source_input in enumerate(input_files, start=1):
            result = roundtrip_one(
                source_input,
                config=config,
            )
            print(f"[{completed_count}/{len(input_files)}] {result.display_name}")
            print_result(result)
            if not result.ok:
                print_failure_detail(result)
            results.append(result)

        return results

    with ProcessPoolExecutor(max_workers=jobs) as executor:
        future_to_source = {
            executor.submit(
                roundtrip_one,
                source_input,
                config=config,
            ): source_input
            for source_input in input_files
        }

        for completed_count, future in enumerate(as_completed(future_to_source), start=1):
            result = future.result()
            print(f"[{completed_count}/{len(input_files)}] {result.display_name}")
            print_result(result)
            if not result.ok:
                print_failure_detail(result)
            results.append(result)

    return results


def main() -> int:
    args = parse_args()

    try:
        validate_tools(args.adf2dms_exe, args.xdms_exe)
        input_files = iter_input_files(args.input_dir, args.recursive, args.limit)
        if not input_files:
            print("No .adf or .dms files found.", file=sys.stderr)
            return 1

        jobs = normalized_jobs(args.jobs, len(input_files))

        temp_context = TemporaryDirectory(prefix="adf-roundtrip-")
        try:
            temp_root = Path(temp_context.name)
            config = RoundtripConfig(
                mode=args.mode,
                adf2dms_exe=args.adf2dms_exe,
                xdms_exe=args.xdms_exe,
                temp_root=temp_root,
                input_root=args.input_dir.resolve(),
                use_bam=args.bam,
            )
            print(
                f"Processing {len(input_files)} file(s) from {args.input_dir} with mode {args.mode} using {jobs} worker process(es)."
            )
            if args.bam:
                print("Bitmap-based skipping enabled: forced by --bam")
            else:
                print("Bitmap-based skipping disabled by default; use --bam to enable it")

            results = run_roundtrips(
                input_files,
                config=config,
                jobs=jobs,
            )
            failures = [result for result in results if not result.ok]

            print()
            print(
                f"SUMMARY  total={len(input_files)}  passed={len(input_files) - len(failures)}  failed={len(failures)}"
            )
            print_dms_size_summary(results)
            if failures:
                return 1

            return 0
        finally:
            if args.keep_temp:
                print(f"Temporary files kept at {temp_context.name}")
                temp_context.cleanup = lambda: None
            else:
                temp_context.cleanup()
    except Exception as error:
        print(str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())