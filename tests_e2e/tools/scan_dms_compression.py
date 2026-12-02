from __future__ import annotations

import argparse
from pathlib import Path
from struct import unpack_from


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_ROOT = REPO_ROOT / "tests_e2e" / "fixtures" / "dms"
DMS_MAGIC = b"DMS!"
DMS_FILE_HEADER_LENGTH = 56
COMPRESSION_MODE_OFFSET = 52
MODE_NAMES = {
    0: "nocomp",
    1: "simple",
    2: "quick",
    3: "medium",
    4: "deep",
    5: "heavy1",
    6: "heavy2",
    7: "heavy3",
    8: "heavy4",
    9: "heavy5",
}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="List compression modes used by DMS files recursively."
    )
    parser.add_argument(
        "root",
        nargs="?",
        type=Path,
        default=DEFAULT_ROOT,
        help=f"Root directory to scan recursively (default: {DEFAULT_ROOT})",
    )
    parser.add_argument(
        "--summary",
        action="store_true",
        help="Print a summary count per compression mode at the end.",
    )
    return parser.parse_args()


def detect_mode(path: Path) -> str:
    header = path.read_bytes()[:DMS_FILE_HEADER_LENGTH]
    if len(header) < DMS_FILE_HEADER_LENGTH:
        return "too-short"
    if header[:4] != DMS_MAGIC:
        return "not-dms"

    mode_id = unpack_from(">H", header, COMPRESSION_MODE_OFFSET)[0]
    return MODE_NAMES.get(mode_id, f"unknown({mode_id})")


def iter_dms_files(root: Path):
    for path in root.rglob("*"):
        if path.is_file() and path.suffix.lower() == ".dms":
            yield path


def main() -> int:
    args = parse_args()
    root = args.root

    if not root.exists():
        print(f"Directory does not exist: {root}")
        return 1

    counts: dict[str, int] = {}
    found_any = False

    for path in sorted(iter_dms_files(root)):
        found_any = True
        mode = detect_mode(path)
        counts[mode] = counts.get(mode, 0) + 1
        print(f"{path}\t{mode}")

    if not found_any:
        print(f"No .dms files found under: {root}")
        return 0

    if args.summary:
        print()
        print("Summary:")
        for mode in sorted(counts):
            print(f"{mode}: {counts[mode]}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())