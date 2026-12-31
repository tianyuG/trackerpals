"""Renders every screen into handheld/build/screenshots from a made-up demo library, using the
desktop build (make -C handheld desktop). The demo files are generated test
tones with invented names, plus the sample songs that ship with the
HivelyTracker and ST-Sound sources if the dependency build fetched them.

    python handheld/tools/screenshots.py

TP_BIN and TP_OUT pick another build and folder.
"""

from __future__ import annotations

import os
import random
import struct
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
HANDHELD = HERE.parent
ROOT = HANDHELD.parent
sys.path[:0] = [str(ROOT / "tests")]

import fixtures  # noqa: E402

# Copied from the Pi screenshot tool (tools/screenshots.py), which imports pygame.
PERIODS = [856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
           428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
           214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113]


def demo_mod(path: Path, title: str, seed: int, notes: tuple[str, ...] = (), channels: int = 4) -> Path:
    """A busier module than the test fixture (4 channels unless asked), so the pattern view has something to show."""
    rng = random.Random(seed)
    waves = [bytes([0x50] * 16 + [0xB0] * 16), bytes(int(60 * ((i % 32) / 16 - 1)) & 0xFF for i in range(32)),
             bytes(rng.randrange(256) for _ in range(64))]
    head = title.encode()[:20].ljust(20, b"\0")
    samples = b""
    for i in range(31):
        name = (notes[i] if i < len(notes) else "").encode()
        if i < len(waves):
            n = len(waves[i]) // 2
            samples += (name if notes else f"inst{i + 1}".encode()).ljust(22, b"\0") + struct.pack(">HBBHH", n, 0, 48, 0, n)
        else:
            samples += name.ljust(22, b"\0") + struct.pack(">HBBHH", 0, 0, 0, 0, 1)
    song = bytes([2, 127]) + bytes([0, 1] + [0] * 126) + (b"M.K." if channels == 4 else f"{channels}CH".encode())
    patterns = b""
    for pat in range(2):
        for row in range(64):
            for c in range(channels):
                ch = c % 4
                cell = b"\0\0\0\0"
                if (ch == 0 and row % 4 == 0) or (ch == 1 and row % 8 == 2) or \
                        (ch == 2 and row % 16 == 0) or (ch == 3 and row % 2 == 1 and rng.random() < 0.6):
                    period = PERIODS[rng.randrange(6, 30)]
                    inst = (1, 2, 1, 3)[ch]
                    effect, param = rng.choice([(0, 0), (0xC, 40), (0xA, 2), (0, 0), (0x4, 0x34)])
                    cell = bytes([(inst & 0xF0) | (period >> 8), period & 0xFF, ((inst & 0xF) << 4) | effect, param])
                patterns += cell
    path.write_bytes(head + samples + song + patterns + b"".join(waves))
    return path



BIN = Path(os.environ.get("TP_BIN", HANDHELD / "build" / "trackerpals-desktop"))
FONTS = HANDHELD / "app" / "TrackerPals" / "fonts"
OUT = Path(os.environ.get("TP_OUT", HANDHELD / "build" / "screenshots"))


NOTES = ("aurora over the", "      harbour", "", "made in one evening", "while it rained", "",
         "play it LOUD, and", "say hello if you use", "any of these samples!", "", "thanks to everyone", "on the late night bbs")


def build_library(music: Path) -> None:
    amiga = music / "Amiga" / "Demoscene"
    c64 = music / "C64"
    nes = music / "NES"
    for d in (amiga, c64, nes, music / "AHX", music / "Atari ST"):
        d.mkdir(parents=True, exist_ok=True)
    names = ["aurora_over_the_harbour.mod", "binary_sunrise.mod", "cold_copper_tracks.mod",
             "dust_on_the_floppy_disk_label_extended_mix.mod", "echoes_of_a_copper_bar.mod",
             "first_light.mod", "glass_rain.mod", "hyperdrive_intro.mod", "late_night_bbs.mod"]
    for i, n in enumerate(names):
        demo_mod(amiga / n, n.split(".")[0].replace("_", " ")[:20], seed=i, notes=NOTES if i == 0 else ())
    fixtures.make_sid(c64 / "lighthouse_keeper.sid", songs=4, title="Lighthouse Keeper")
    fixtures.make_sid(c64 / "rasterline.sid", songs=1, title="Rasterline")
    fixtures.make_nsf(nes / "pixel_quest.nsf", songs=6, title="Pixel Quest")
    # A zip, browsed like a folder.
    import zipfile
    tmpmods = music.parent / "zipsrc"
    tmpmods.mkdir(exist_ok=True)
    with zipfile.ZipFile(music / "Amiga" / "module_pack.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for i, n in enumerate(["kosmic_drift.mod", "neon_grid.mod", "starfield_loader.mod"]):
            z.write(demo_mod(tmpmods / n, n.split(".")[0].replace("_", " "), seed=40 + i), f"Collection/{n}")
        z.write(fixtures.make_sid(tmpmods / "zipped.sid", songs=2, title="Zipped Tune"), "Collection/C64/zipped.sid")
        z.writestr("readme.txt", "not a tune")
    # An MP3 (only if ffmpeg can make one), shown when the filter allows.
    mp3 = music / "NES" / "chiptune_cover.mp3"
    if shutil.which("ffmpeg"):
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                        "sine=frequency=330:duration=20,volume=6", "-ac", "2", "-ar", "44100",
                        "-metadata", "title=Chiptune Cover", "-metadata", "artist=Demo Band", str(mp3)], check=False)
    src = HANDHELD / "build" / "host-deps-src"
    for f in ["hivelytracker/Songs/karma.ahx", "hivelytracker/Songs/sunspots.hvl"]:
        if (src / f).exists():
            shutil.copy(src / f, music / "AHX")
    for f in ["StSound/YmSampleFiles/ANCOOL1.YM", "StSound/YmSampleFiles/jess1.ym"]:
        if (src / f).exists():
            shutil.copy(src / f, music / "Atari ST")


def run(data: Path, music: Path, shot: str | None, keys: str = "", frames: int = 0) -> None:
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", TP_DATA=str(data),
               TP_FONTS=str(FONTS), TP_KEYS=keys, TP_FRAMES=str(frames))
    bmp = data / "shot.bmp"
    env["TP_SCREENSHOT"] = str(bmp)
    subprocess.run([str(BIN), str(music)], env=env, check=True, timeout=120)
    if shot:
        from PIL import Image
        OUT.mkdir(parents=True, exist_ok=True)
        Image.open(bmp).save(OUT / f"{shot}.png")
        print(OUT / f"{shot}.png")


def main() -> None:
    tmp = Path(tempfile.mkdtemp())
    music = tmp / "Music"
    data = tmp / "data"
    build_library(music)
    run(data, music, None)  # first run indexes the library

    db = sqlite3.connect(data / "trackerpals.db")

    def sub_id(path: Path, sub: int = 0) -> int:
        return db.execute("SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id "
                          "WHERE l.path = ? AND s.subsong = ?", (str(path), sub)).fetchone()[0]

    amiga = music / "Amiga" / "Demoscene"
    now = time.time()
    for i, (name, stars) in enumerate([("aurora_over_the_harbour.mod", 5), ("binary_sunrise.mod", 3),
                                        ("first_light.mod", 4), ("late_night_bbs.mod", None)]):
        sid = sub_id(amiga / name)
        if stars:
            db.execute("UPDATE subsongs SET rating = ? WHERE id = ?", (stars, sid))
        db.execute("INSERT INTO plays(subsong_id, played_at) VALUES (?, ?)", (sid, now - 3600 * (i * 7 + 2)))
    db.execute("UPDATE subsongs SET rating = 5 WHERE id = ?", (sub_id(music / "C64" / "lighthouse_keeper.sid", 1),))
    for name, items in [("Late night coding", [amiga / "glass_rain.mod", amiga / "first_light.mod"]),
                        ("Chip favourites", [music / "C64" / "rasterline.sid", amiga / "binary_sunrise.mod"])]:
        cur = db.execute("INSERT INTO playlists(name, created_at) VALUES (?, ?)", (name, now))
        for pos, p in enumerate(items):
            db.execute("INSERT INTO playlist_items(playlist_id, subsong_id, position) VALUES (?,?,?)",
                       (cur.lastrowid, sub_id(p), pos))
    queue = [amiga / "glass_rain.mod", music / "C64" / "rasterline.sid", amiga / "cold_copper_tracks.mod",
             music / "NES" / "pixel_quest.nsf"]
    for pos, p in enumerate(queue):
        db.execute("INSERT INTO queue(position, subsong_id) VALUES (?, ?)", (pos, sub_id(p)))
    db.commit()

    def shot(name: str, folder: Path, keys: str = "", sel: int = 0, sort: int = 0, frames: int = 0) -> None:
        """Every shot starts from a known browser state; the app saves these as it goes."""
        for k, v in (("last_folder", str(folder)), ("last_sel", str(sel)), ("sort", str(sort)), ("show", "1")):
            db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES (?, ?)", (k, v))
        db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('queue_position', '1')")
        db.commit()
        run(data, music, name, keys, frames)

    # Root folders sort A-Z: AHX, Amiga, Atari ST, C64, NES.
    shot("browser-folders", music)
    shot("queue", music, "FN1")  # before anything plays and changes the queue
    shot("browser-recent", amiga, sort=2)
    shot("browser-select", amiga, "X,DOWN,DOWN,X,DOWN,DOWN,X")
    shot("browser-subsongs", music / "C64", "RIGHT")
    shot("menu", music, "Y")
    shot("now-playing-mod", amiga, "A", frames=240)
    shot("menu-now-playing", amiga, "A,Y", frames=30)
    shot("now-playing-sid", music / "C64", "RIGHT,DOWN,DOWN,A", frames=120)
    shot("now-playing-ahx", music / "AHX", "A", frames=200)
    shot("now-playing-ym", music / "Atari ST", "DOWN,A", frames=200)
    shot("info", amiga, "HOLDX")
    shot("info-notes", amiga, "HOLDX,RIGHT")
    shot("playlists", music, "Y,DOWN,A")
    shot("browser-filter", music / "NES", "L2")
    shot("now-playing-mp3", music / "NES", "L2,A", frames=120)
    shot("browser-zip", music / "Amiga", "DOWN")
    shot("browser-in-zip", music / "Amiga" / "module_pack.zip" / "Collection")
    shot("library", music, "Y,DOWN,DOWN,DOWN,A")
    # "li": from Q, eight right to O... down to L, then up and one left to I.
    shot("search", music, "FN2,Y" + ",RRIGHT" * 8 + ",RDOWN,RPRESS,RUP,RLEFT,RPRESS,LDOWN", frames=8)
    shot("add-to-queue", amiga, "DOWN,LRIGHT")
    shot("add-to-playlist", amiga, "DOWN,LLEFT")
    shot("keyboard", music, "Y,DOWN,A,X,B,DOWN,DOWN", frames=8)
    shot("now-playing-tracker-view", amiga, "A,LPRESS,LDOWN", frames=240)
    shot("now-playing-scrubber", amiga, "A,RPRESS,RRIGHT,RRIGHT", frames=200)
    shot("queue-folder", music, "SELECT" + ",R1" * 7 + ",FN1,RIGHT", sel=1)  # it changes the queue
    shot("queue-ticked", amiga, "A,FN1,RIGHT,DOWN,L2,DOWN,X,DOWN,X", frames=90)
    shot("settings", music, "Y,DOWN,DOWN,DOWN,DOWN,A")
    db.execute("UPDATE tracks SET hidden = 1 WHERE id IN (SELECT track_id FROM locations WHERE path LIKE '%binary_sunrise%' OR path LIKE '%glass_rain%')")
    db.commit()
    shot("browser-hidden", amiga, "DOWN,DOWN")
    shot("unhide", amiga, "DOWN,A")

if __name__ == "__main__":
    main()
