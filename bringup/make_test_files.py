"""Writes one small test file per engine (MOD, SID, NSF) into a folder, for
checking audio before your own files are on the Pi.

    .venv/bin/python bringup/make_test_files.py ~/Music/test-tones
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tests"))

import fixtures  # noqa: E402

out = Path(sys.argv[1] if len(sys.argv) > 1 else "test-tones").expanduser()
out.mkdir(parents=True, exist_ok=True)
for path in (fixtures.make_mod(out / "test.mod"), fixtures.make_sid(out / "test.sid"),
             fixtures.make_nsf(out / "test.nsf")):
    print(path)
