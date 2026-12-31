"""Amiga formats through UADE: listing, playing on, Info, and the helper that is
started ahead of a UADE tune. Uses the AHX song that ships with UADE's source,
under a name only UADE takes, so the dependency build must have fetched it.
Run: python3 handheld/tests/test_uade.py (TP_BIN picks another build)."""
import os
import subprocess
import time
from pathlib import Path

from test_search import Player, shots

SONG = Path(__file__).resolve().parents[1] / "build" / "host-deps-src" / "uade" / "songs" / "AHX.Cruisin"


def helpers_while(p: Player, folder: Path, keys: str) -> int:
    """How many UADE helpers the player has running a moment after the keys."""
    db = p.db
    for item in (("last_folder", str(folder)), ("last_sel", "0"), ("queue_position", "-1")):
        db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES (?, ?)", item)
    db.execute("DELETE FROM queue")
    db.commit()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", TP_DATA=str(p.data),
               TP_FONTS=str(shots.FONTS), TP_KEYS=keys, TP_FRAMES="150", TP_SCREENSHOT=str(p.data / "shot.bmp"))
    app = subprocess.Popen([str(shots.BIN), str(p.music)], env=env)
    most = 0
    while app.poll() is None:
        out = subprocess.run(["pgrep", "-P", str(app.pid), "uadecore"], capture_output=True, text=True).stdout
        most = max(most, len(out.split()))
        time.sleep(0.1)
    assert app.returncode == 0
    return most


def main() -> None:
    if not SONG.exists():
        print("skipped: no UADE source in build/host-deps-src")
        return
    p = Player()
    custom = p.music / "Custom"
    custom.mkdir()
    mod = p.music / "Amiga" / "Demoscene" / "binary_sunrise.mod"
    # Each a little different, so that none is a copy of another tune.
    for source, name in ((mod, "a_intro.mod"), (SONG, "b_cruisin.thx"), (mod, "c_middle.mod"),
                         (SONG, "thx.d_cruisin")):  # the last with an Amiga-style name: the format first
        (custom / name).write_bytes(source.read_bytes() + name.encode())
    (custom / "e_notes.txt").write_text("not a tune")

    out = subprocess.run([str(shots.BIN), "--info", str(custom / "b_cruisin.thx")], capture_output=True, text=True,
                         timeout=60, env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"))
    assert out.returncode == 0, out.stderr
    info = dict(line.split("=", 1) for line in out.stdout.splitlines() if "=" in line)
    assert info["title"] == "Cruisin" and info["format"] == "AHX v2", info
    assert float(info["duration"]) > 60, "the usual play time, as the format doesn't say"

    play = p.play
    assert play("DOWN,A", custom) == "b_cruisin.thx"
    assert play("DOWN,A,R1", custom) == "c_middle.mod", "on to the next file"
    assert play("A,R1", custom) == "b_cruisin.thx", "and into a UADE tune"
    assert play("DOWN,DOWN,DOWN,A,L1", custom) == "c_middle.mod"
    assert play("DOWN,DOWN,DOWN,A", custom) == "thx.d_cruisin"
    assert play("DOWN,DOWN,DOWN,A,L1,L1", custom) == "b_cruisin.thx", "from one UADE tune to another"
    assert play("DOWN,A,RIGHT,RIGHT,RIGHT", custom) == "b_cruisin.thx", "seeking forward"
    assert play("DOWN,A,RIGHT,RIGHT,LEFT", custom) == "b_cruisin.thx", "and back"
    listed = {r[0] for r in p.db.execute("SELECT path FROM locations WHERE path LIKE '%/Custom/%'")}
    assert not any(x.endswith("e_notes.txt") for x in listed)

    # A module with a UADE tune after it: the helper is ready before it is needed.
    assert helpers_while(p, custom, "A") == 1
    # Nothing from UADE coming up: no helper.
    assert helpers_while(p, p.music / "Amiga" / "Demoscene", "A") == 0
    print("ok")


if __name__ == "__main__":
    main()
