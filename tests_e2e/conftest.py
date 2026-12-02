from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[1]
FIXTURE_DIR = REPO_ROOT / "tests_e2e" / "fixtures"
FIXTURE_DMS_DIR = FIXTURE_DIR / "dms"
FIXTURE_ADF_DIR = FIXTURE_DIR / "adf"


def _collect_fixture_paths(directory: Path, suffix: str) -> list[Path]:
    return sorted(
        path for path in directory.rglob("*") if path.is_file() and path.suffix.lower() == suffix
    )


def _find_binary(candidates: list[Path], description: str) -> Path:
    for candidate in candidates:
        if candidate.exists():
            return candidate

    raise pytest.UsageError(
        f"Could not find {description}. Checked: "
        + ", ".join(str(candidate) for candidate in candidates)
    )


@pytest.fixture(scope="session")
def repo_root() -> Path:
    return REPO_ROOT


@pytest.fixture(scope="session")
def fixture_dir() -> Path:
    if not FIXTURE_DIR.exists():
        raise pytest.UsageError(f"Fixture directory does not exist: {FIXTURE_DIR}")
    return FIXTURE_DIR


@pytest.fixture(scope="session")
def fixture_dms_dir(fixture_dir: Path) -> Path:
    if not FIXTURE_DMS_DIR.exists():
        raise pytest.UsageError(f"DMS fixture directory does not exist: {FIXTURE_DMS_DIR}")
    return FIXTURE_DMS_DIR


@pytest.fixture(scope="session")
def fixture_adf_dir(fixture_dir: Path) -> Path:
    if not FIXTURE_ADF_DIR.exists():
        raise pytest.UsageError(f"ADF fixture directory does not exist: {FIXTURE_ADF_DIR}")
    return FIXTURE_ADF_DIR


@pytest.fixture(scope="session")
def fixture_dms_paths(fixture_dms_dir: Path) -> list[Path]:
    paths = _collect_fixture_paths(fixture_dms_dir, ".dms")
    if not paths:
        raise pytest.UsageError(f"No DMS fixtures found in {fixture_dms_dir}")
    return paths


@pytest.fixture(scope="session")
def fixture_adf_paths(fixture_adf_dir: Path) -> list[Path]:
    return _collect_fixture_paths(fixture_adf_dir, ".adf")


def pytest_addoption(parser: pytest.Parser) -> None:
    parser.addoption("--exe", metavar="PATH", help="Test an existing adf2dms executable")


@pytest.fixture(scope="session")
def adf2dms_exe(repo_root: Path, request: pytest.FixtureRequest) -> Path:
    exe_option = request.config.getoption("--exe")
    if exe_option is not None:
        exe_path = Path(exe_option).resolve()
        if not exe_path.is_file():
            raise pytest.UsageError(f"adf2dms executable not found: {exe_path}")
        return exe_path
    return _find_binary(
        [repo_root / "build" / "adf2dms.exe"],
        "adf2dms executable",
    )


@pytest.fixture(scope="session")
def xdms_exe(repo_root: Path) -> Path:
    return _find_binary(
        [
            repo_root / "tests_e2e" / "tools" / "xdms_x64_1.3.3.exe",
        ],
        "xdms executable",
    )