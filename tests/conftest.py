import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))

import fixtures  # noqa: E402
from trackerpals.engines import Registry  # noqa: E402
from trackerpals.library import Database, Scanner  # noqa: E402


@pytest.fixture(scope="session")
def registry():
    return Registry.default()


@pytest.fixture
def library(tmp_path):
    """A music folder with one file per engine, plus a subfolder."""
    root = tmp_path / "Music"
    (root / "Amiga").mkdir(parents=True)
    (root / "C64").mkdir()
    fixtures.make_mod(root / "Amiga" / "first.mod", "first")
    fixtures.make_mod(root / "Amiga" / "second.mod", "second")
    fixtures.make_sid(root / "C64" / "tune.sid", songs=2)
    fixtures.make_nsf(root / "game.nsf", songs=3)
    (root / "readme.txt").write_text("not music")
    return root


@pytest.fixture
def db(tmp_path):
    return Database(tmp_path / "library.db")


@pytest.fixture
def scanner(db, registry):
    return Scanner(db, registry)
