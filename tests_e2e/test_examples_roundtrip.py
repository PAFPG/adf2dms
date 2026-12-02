from __future__ import annotations

import hashlib
import struct
import subprocess
from dataclasses import dataclass
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[1]
FIXTURE_DIR = REPO_ROOT / "tests_e2e" / "fixtures"
DMS_FIXTURE_DIR = FIXTURE_DIR / "dms"
ADF_FIXTURE_DIR = FIXTURE_DIR / "adf"


def collect_fixture_paths(directory: Path, suffix: str) -> tuple[Path, ...]:
    if not directory.exists():
        return ()
    return tuple(
        sorted(
            path
            for path in directory.rglob("*")
            if path.is_file() and path.suffix.lower() == suffix
        )
    )


ROUNDTRIP_DMS_PATHS = collect_fixture_paths(DMS_FIXTURE_DIR, ".dms")
ROUNDTRIP_ADF_PATHS = collect_fixture_paths(ADF_FIXTURE_DIR, ".adf")

DMS_FILE_HEADER_LENGTH = 56
DMS_INFO_HEADER_LENGTH = 50
DMS_TRACK_HEADER_LENGTH = 20
ADF_CYLINDER_LENGTH = 11264
INFO_BITS_NOZERO = 1
SPECIAL_TRACK_FILE_ID_DIZ = 80
SPECIAL_TRACK_BANNER = 0xFFFF
VOLATILE_FILE_HEADER_OFFSETS = (12, 13, 14, 15, 42, 43, 44, 45, 54, 55)
KNOWN_MODES = ("nocomp", "simple", "quick", "medium", "deep", "heavy1", "heavy2")
MODE_IDS = {mode: index for index, mode in enumerate(KNOWN_MODES)}
EXPECTED_MACHINE_CPU = 1
EXPECTED_CPU_COPRO = 0
EXPECTED_MACHINE_TYPE = 1


def crc16(data: bytes) -> int:
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


@dataclass(frozen=True)
class DmsHeader:
    raw_file_header: bytes
    info_bits: int
    lowest_track: int
    highest_track: int
    packed_size: int
    unpacked_size: int
    os_version: int
    os_revision: int
    machine_cpu: int
    cpu_copro: int
    machine_type: int
    diskette_type2: int
    cpu_speed: int
    version_creator: int
    version_needed: int
    diskette_type: int
    compression_mode: int


@dataclass(frozen=True)
class DmsTrack:
    number: int
    unused: int
    archive_packed_length: int
    runtime_packed_length: int
    unpacked_length: int
    control_flags: int
    compression_mode: int
    unpacked_checksum: int
    packed_crc: int
    header_crc: int
    raw_header: bytes
    payload: bytes


@dataclass(frozen=True)
class ParsedDms:
    path: Path
    file_size: int
    header: DmsHeader
    tracks: tuple[DmsTrack, ...]


def data_tracks(dms: ParsedDms) -> list[DmsTrack]:
    return [track for track in dms.tracks if 0 <= track.number < 80]


def infer_mode_from_name(path: Path, *, default: str = "heavy2") -> str:
    name = path.stem.lower()
    for mode in KNOWN_MODES:
        if mode in name:
            return mode
    return default


def infer_nozero_from_name(path: Path, *, default: bool = True) -> bool:
    name = path.stem.lower()
    if "bam" in name:
        return False
    if "nozero" in name:
        return True
    return default


def infer_adf_fixture_mode(path: Path) -> str:
    return infer_mode_from_name(path, default="heavy2")


def md5sum(path: Path) -> str:
    digest = hashlib.md5()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def normalize_file_header(raw_file_header: bytes) -> bytes:
    normalized = bytearray(raw_file_header)
    for offset in VOLATILE_FILE_HEADER_OFFSETS:
        normalized[offset] = 0
    return bytes(normalized)


def header_signature(header: DmsHeader) -> tuple[int, ...]:
    return (
        header.info_bits,
        header.lowest_track,
        header.highest_track,
        header.packed_size,
        header.unpacked_size,
        header.os_version,
        header.os_revision,
        header.machine_cpu,
        header.cpu_copro,
        header.machine_type,
        header.diskette_type2,
        header.cpu_speed,
        header.version_creator,
        header.version_needed,
        header.diskette_type,
        header.compression_mode,
    )


def parse_dms(path: Path) -> ParsedDms:
    raw = path.read_bytes()
    if len(raw) < DMS_FILE_HEADER_LENGTH:
        raise AssertionError(f"{path} is shorter than a DMS file header")
    if raw[:4] != b"DMS!":
        raise AssertionError(f"{path} does not start with DMS! magic")

    info = raw[4:4 + DMS_INFO_HEADER_LENGTH]
    header = DmsHeader(
        raw_file_header=raw[:DMS_FILE_HEADER_LENGTH],
        info_bits=struct.unpack_from(">I", info, 4)[0],
        lowest_track=struct.unpack_from(">H", info, 12)[0],
        highest_track=struct.unpack_from(">H", info, 14)[0],
        packed_size=struct.unpack_from(">I", info, 16)[0],
        unpacked_size=struct.unpack_from(">I", info, 20)[0],
        os_version=struct.unpack_from(">H", info, 24)[0],
        os_revision=struct.unpack_from(">H", info, 26)[0],
        machine_cpu=struct.unpack_from(">H", info, 28)[0],
        cpu_copro=struct.unpack_from(">H", info, 30)[0],
        machine_type=struct.unpack_from(">H", info, 32)[0],
        diskette_type2=struct.unpack_from(">H", info, 34)[0],
        cpu_speed=struct.unpack_from(">H", info, 36)[0],
        version_creator=struct.unpack_from(">H", info, 42)[0],
        version_needed=struct.unpack_from(">H", info, 44)[0],
        diskette_type=struct.unpack_from(">H", info, 46)[0],
        compression_mode=struct.unpack_from(">H", info, 48)[0],
    )

    tracks: list[DmsTrack] = []
    offset = DMS_FILE_HEADER_LENGTH
    while offset < len(raw):
        header_end = offset + DMS_TRACK_HEADER_LENGTH
        if header_end > len(raw):
            raise AssertionError(f"{path} ends inside a track header at offset {offset}")

        track_header = raw[offset:header_end]
        if track_header[:2] != b"TR":
            raise AssertionError(f"{path} has invalid track header magic at offset {offset}")

        archive_packed_length = struct.unpack_from(">H", track_header, 6)[0]
        payload_end = header_end + archive_packed_length
        if payload_end > len(raw):
            raise AssertionError(
                f"{path} track at offset {offset} overruns file size"
            )

        tracks.append(
            DmsTrack(
                number=struct.unpack_from(">H", track_header, 2)[0],
                unused=struct.unpack_from(">H", track_header, 4)[0],
                archive_packed_length=archive_packed_length,
                runtime_packed_length=struct.unpack_from(">H", track_header, 8)[0],
                unpacked_length=struct.unpack_from(">H", track_header, 10)[0],
                control_flags=track_header[12],
                compression_mode=track_header[13],
                unpacked_checksum=struct.unpack_from(">H", track_header, 14)[0],
                packed_crc=struct.unpack_from(">H", track_header, 16)[0],
                header_crc=struct.unpack_from(">H", track_header, 18)[0],
                raw_header=track_header,
                payload=raw[header_end:payload_end],
            )
        )
        offset = payload_end

    return ParsedDms(path=path, file_size=len(raw), header=header, tracks=tuple(tracks))


def unpack_dms_to_adf(xdms_exe: Path, source_dms: Path, work_dir: Path) -> Path:
    subprocess.run(
        [str(xdms_exe), "u", str(source_dms)],
        cwd=work_dir,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    output_adf = work_dir / f"{source_dms.stem}.adf"
    assert output_adf.exists(), f"xdms did not produce {output_adf}"
    return output_adf


def pack_adf_to_dms(
    adf2dms_exe: Path,
    source_adf: Path,
    output_dms: Path,
    mode: str,
    *,
    nozero: bool,
) -> None:
    command = [str(adf2dms_exe), "--mode", mode]
    if not nozero:
        command.append("--bam")
    command.extend([str(source_adf), str(output_dms)])

    subprocess.run(
        command,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    assert output_dms.exists(), f"adf2dms did not produce {output_dms}"


def validate_generated_dms_structure(
    generated: ParsedDms,
    *,
    input_adf_size: int,
    requested_mode: str,
    requested_nozero: bool,
) -> list[str]:
    failures: list[str] = []
    expected_track_count = input_adf_size // ADF_CYLINDER_LENGTH
    normal_tracks = data_tracks(generated)
    packed_total = sum(track.archive_packed_length for track in generated.tracks)
    unpacked_total = sum(track.unpacked_length for track in generated.tracks)

    if generated.header.lowest_track != 0:
        failures.append(
            f"Lowest track mismatch: expected 0, got {generated.header.lowest_track}"
        )

    expected_highest_track = expected_track_count - 1 if expected_track_count > 0 else 0
    if generated.header.highest_track != expected_highest_track:
        failures.append(
            f"Highest track mismatch: expected {expected_highest_track}, got {generated.header.highest_track}"
        )

    if generated.header.unpacked_size != input_adf_size:
        failures.append(
            f"Unpacked size mismatch: expected {input_adf_size}, got {generated.header.unpacked_size}"
        )

    if generated.header.compression_mode != MODE_IDS[requested_mode]:
        failures.append(
            f"Header compression mode mismatch: expected {MODE_IDS[requested_mode]}, got {generated.header.compression_mode}"
        )

    if generated.header.machine_cpu != EXPECTED_MACHINE_CPU:
        failures.append(
            f"Machine CPU mismatch: expected {EXPECTED_MACHINE_CPU}, got {generated.header.machine_cpu}"
        )

    if generated.header.cpu_copro != EXPECTED_CPU_COPRO:
        failures.append(
            f"CPU coprocessor mismatch: expected {EXPECTED_CPU_COPRO}, got {generated.header.cpu_copro}"
        )

    if generated.header.machine_type != EXPECTED_MACHINE_TYPE:
        failures.append(
            f"Machine type mismatch: expected {EXPECTED_MACHINE_TYPE}, got {generated.header.machine_type}"
        )

    if requested_nozero and (generated.header.info_bits & INFO_BITS_NOZERO) == 0:
        failures.append(
            "Header NOZERO bit is not set even though full-cylinder archiving was requested"
        )

    if generated.header.packed_size != packed_total:
        failures.append(
            f"Packed size mismatch: expected {packed_total}, got {generated.header.packed_size}"
        )

    if generated.header.unpacked_size != unpacked_total:
        failures.append(
            f"Header unpacked size does not match track payloads: expected {unpacked_total}, got {generated.header.unpacked_size}"
        )

    expected_file_size = (
        DMS_FILE_HEADER_LENGTH + len(generated.tracks) * DMS_TRACK_HEADER_LENGTH + packed_total
    )
    if generated.file_size != expected_file_size:
        failures.append(
            f"Archive size mismatch: expected {expected_file_size}, got {generated.file_size}"
        )

    if len(normal_tracks) != expected_track_count:
        failures.append(
            f"Normal track count mismatch: expected {expected_track_count}, got {len(normal_tracks)}"
        )

    for index, track in enumerate(normal_tracks):
        if track.number != index:
            failures.append(
                f"Track numbering mismatch at index {index}: expected {index}, got {track.number}"
            )
            break

        if track.unpacked_length != ADF_CYLINDER_LENGTH:
            failures.append(
                f"Track {index} unpacked length mismatch: expected {ADF_CYLINDER_LENGTH}, got {track.unpacked_length}"
            )
            break

        if not 0 <= track.compression_mode <= MODE_IDS[KNOWN_MODES[-1]]:
            failures.append(
                f"Track {index} has invalid compression mode {track.compression_mode}"
            )
            break

    return failures


def compare_dms_metadata_and_layout(original: ParsedDms, generated: ParsedDms) -> list[str]:
    failures: list[str] = []
    original_tracks = data_tracks(original)
    generated_tracks = data_tracks(generated)

    original_count = original.header.highest_track - original.header.lowest_track + 1
    generated_count = generated.header.highest_track - generated.header.lowest_track + 1
    if generated_count != original_count:
        failures.append(
            f"Cylinder count mismatch: expected {original_count}, got {generated_count}"
        )

    if len(generated_tracks) != len(original_tracks):
        failures.append(
            f"Normal data-track count mismatch: expected {len(original_tracks)}, got {len(generated_tracks)}"
        )
        return failures

    if generated.header.compression_mode != original.header.compression_mode:
        failures.append(
            f"Archive compression mode mismatch: expected {original.header.compression_mode}, got {generated.header.compression_mode}"
        )

    generated_methods = {track.compression_mode for track in generated_tracks}
    if any(method > generated.header.compression_mode for method in generated_methods):
        failures.append(
            "Generated archive uses a data-cylinder compression method higher than the archive mode: "
            f"archive mode {generated.header.compression_mode}, data methods {sorted(generated_methods)}"
        )

    for index, (original_track, generated_track) in enumerate(
        zip(original_tracks, generated_tracks)
    ):
        if generated_track.unpacked_length != original_track.unpacked_length:
            failures.append(
                f"Cylinder {index} unpacked length mismatch: expected {original_track.unpacked_length}, got {generated_track.unpacked_length}"
            )
            break

        if generated_track.unpacked_checksum != original_track.unpacked_checksum:
            failures.append(
                f"Cylinder {index} unpacked checksum mismatch: expected 0x{original_track.unpacked_checksum:04X}, got 0x{generated_track.unpacked_checksum:04X}"
            )
            break

    return failures


def validate_dms_crc_fields(dms: ParsedDms) -> list[str]:
    failures: list[str] = []
    file_header_crc = struct.unpack_from(">H", dms.header.raw_file_header, DMS_FILE_HEADER_LENGTH - 2)[0]
    calculated_file_header_crc = crc16(dms.header.raw_file_header[4:DMS_FILE_HEADER_LENGTH - 2])
    if file_header_crc != calculated_file_header_crc:
        failures.append(
            f"File header CRC mismatch in {dms.path.name}: expected 0x{file_header_crc:04X}, got 0x{calculated_file_header_crc:04X}"
        )

    for index, track in enumerate(dms.tracks):
        header_crc = crc16(track.raw_header[:18])
        if header_crc != track.header_crc:
            failures.append(
                f"Track {track.number} header CRC mismatch in {dms.path.name}: expected 0x{track.header_crc:04X}, got 0x{header_crc:04X}"
            )
            break

        payload_crc = crc16(track.payload)
        if payload_crc != track.packed_crc:
            failures.append(
                f"Track {track.number} payload CRC mismatch in {dms.path.name}: expected 0x{track.packed_crc:04X}, got 0x{payload_crc:04X}"
            )
            break

    return failures


def test_fixture_set_is_present(fixture_dms_paths: list[Path]) -> None:
    assert fixture_dms_paths


def test_cli_without_arguments_shows_usage_only(adf2dms_exe: Path) -> None:
    result = subprocess.run(
        [str(adf2dms_exe)],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )

    assert result.returncode == 0
    assert "Usage:" in result.stdout
    assert "Error:" not in result.stdout
    assert result.stderr == ""


def test_cli_derives_output_path_from_input_name(
    adf2dms_exe: Path,
    tmp_path: Path,
) -> None:
    if not ROUNDTRIP_ADF_PATHS:
        pytest.skip("No ADF fixtures available")

    source_fixture = min(ROUNDTRIP_ADF_PATHS, key=lambda path: path.stat().st_size)
    source_adf = tmp_path / source_fixture.name
    expected_output = source_adf.with_suffix(".dms")

    source_adf.write_bytes(source_fixture.read_bytes())
    result = subprocess.run(
        [str(adf2dms_exe), str(source_adf)],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )

    assert result.returncode == 0, result.stderr or result.stdout
    assert expected_output.exists()
    assert f"Saved to {expected_output}" in result.stdout
    assert parse_dms(expected_output).header.compression_mode == MODE_IDS["heavy2"]


@pytest.mark.parametrize(
    "fixture_path",
    ROUNDTRIP_DMS_PATHS,
    ids=lambda path: path.name,
)
def test_examples_roundtrip(
    fixture_path: Path,
    tmp_path: Path,
    adf2dms_exe: Path,
    xdms_exe: Path,
) -> None:
    original_dms = parse_dms(fixture_path)
    mode = infer_mode_from_name(fixture_path)
    nozero = (original_dms.header.info_bits & INFO_BITS_NOZERO) != 0
    original_adf = unpack_dms_to_adf(xdms_exe, fixture_path, tmp_path)
    generated_dms = tmp_path / f"{fixture_path.stem}.roundtrip.dms"

    pack_adf_to_dms(adf2dms_exe, original_adf, generated_dms, mode, nozero=nozero)

    regenerated_dms = parse_dms(generated_dms)
    failures = validate_generated_dms_structure(
        regenerated_dms,
        input_adf_size=original_adf.stat().st_size,
        requested_mode=mode,
        requested_nozero=nozero,
    )
    failures.extend(compare_dms_metadata_and_layout(original_dms, regenerated_dms))
    failures.extend(validate_dms_crc_fields(original_dms))
    failures.extend(validate_dms_crc_fields(regenerated_dms))

    roundtrip_adf = unpack_dms_to_adf(xdms_exe, generated_dms, tmp_path)
    original_md5 = md5sum(original_adf)
    roundtrip_md5 = md5sum(roundtrip_adf)

    if roundtrip_md5 != original_md5:
        failures.append(
            f"ADF MD5 mismatch after roundtrip: expected {original_md5}, got {roundtrip_md5}"
        )

    assert not failures, (
        f"Fixture {fixture_path.name} failed end-to-end checks:\n- "
        + "\n- ".join(failures)
    )


@pytest.mark.parametrize(
    "fixture_path",
    ROUNDTRIP_ADF_PATHS,
    ids=lambda path: path.name,
)
def test_adf_examples_roundtrip(
    fixture_path: Path,
    tmp_path: Path,
    adf2dms_exe: Path,
    xdms_exe: Path,
) -> None:
    mode = infer_adf_fixture_mode(fixture_path)
    nozero = infer_nozero_from_name(fixture_path, default=True)
    generated_dms = tmp_path / f"{fixture_path.stem}.roundtrip.dms"

    pack_adf_to_dms(adf2dms_exe, fixture_path, generated_dms, mode, nozero=nozero)

    regenerated_dms = parse_dms(generated_dms)
    failures = validate_generated_dms_structure(
        regenerated_dms,
        input_adf_size=fixture_path.stat().st_size,
        requested_mode=mode,
        requested_nozero=nozero,
    )
    failures.extend(validate_dms_crc_fields(regenerated_dms))

    roundtrip_adf = unpack_dms_to_adf(xdms_exe, generated_dms, tmp_path)
    original_md5 = md5sum(fixture_path)
    roundtrip_md5 = md5sum(roundtrip_adf)

    if roundtrip_md5 != original_md5:
        failures.append(
            f"ADF MD5 mismatch after roundtrip: expected {original_md5}, got {roundtrip_md5}"
        )

    assert not failures, (
        f"ADF fixture {fixture_path.name} failed end-to-end checks:\n- "
        + "\n- ".join(failures)
    )


if __name__ == "__main__":
    raise SystemExit(pytest.main([__file__]))