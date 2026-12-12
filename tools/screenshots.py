"""Renders the screenshots in docs/screenshots from a made-up demo library.

    python tools/screenshots.py            # 800x480 (HyperPixel 4.0)
    python tools/screenshots.py --size 1280x720

Runs headless (SDL dummy driver, no sound card). The demo files are generated
test tones with invented names, not real songs.
"""

from __future__ import annotations

import argparse
import os
import random
import struct
import sys
import tempfile
import time
from pathlib import Path

os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
os.environ.setdefault("SDL_AUDIODRIVER", "dummy")

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / "tests")]

import pygame  # noqa: E402

import fixtures  # noqa: E402
from trackerpals.audio import NullOutput  # noqa: E402
from trackerpals.config import Config  # noqa: E402
from trackerpals.ui.app import App  # noqa: E402
from trackerpals.ui.screens import PlaylistsScreen, QueueScreen  # noqa: E402

PERIODS = [856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
           428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
           214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113]


def demo_mod(path: Path, title: str, seed: int) -> Path:
    """A busier 4-channel module than the test fixture, so the pattern view has something to show."""
    rng = random.Random(seed)
    waves = [bytes([0x50] * 16 + [0xB0] * 16), bytes(int(60 * ((i % 32) / 16 - 1)) & 0xFF for i in range(32)),
             bytes(rng.randrange(256) for _ in range(64))]
    head = title.encode()[:20].ljust(20, b"\0")
    samples = b""
    for i in range(31):
        if i < len(waves):
            n = len(waves[i]) // 2
            samples += f"inst{i + 1}".encode().ljust(22, b"\0") + struct.pack(">HBBHH", n, 0, 48, 0, n)
        else:
            samples += bytes(22) + struct.pack(">HBBHH", 0, 0, 0, 0, 1)
    song = bytes([2, 127]) + bytes([0, 1] + [0] * 126) + b"M.K."
    patterns = b""
    for pat in range(2):
        for row in range(64):
            for ch in range(4):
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


def build_library(root: Path) -> None:
    amiga = root / "Amiga" / "Demoscene"
    keygen = root / "Keygen"
    c64 = root / "C64"
    nes = root / "NES"
    for d in (amiga, keygen, c64, nes):
        d.mkdir(parents=True, exist_ok=True)
    names = ["aurora_over_the_harbour.mod", "binary_sunrise.mod", "cold_copper_tracks.mod",
             "dust_on_the_floppy_disk_label_extended_mix.mod", "echoes_of_a_copper_bar.mod",
             "first_light.mod", "glass_rain.mod", "hyperdrive_intro.mod", "late_night_bbs.mod"]
    for i, n in enumerate(names):
        demo_mod(amiga / n, n.split(".")[0].replace("_", " ")[:20], seed=i)
    for i, n in enumerate(["crackme_theme.xm", "patch_loader.mod", "serial_please.mod"]):
        demo_mod(keygen / n.replace(".xm", ".mod"), n.split(".")[0], seed=50 + i)
    fixtures.make_sid(c64 / "lighthouse_keeper.sid", songs=4, title="Lighthouse Keeper")
    fixtures.make_sid(c64 / "rasterline.sid", songs=1, title="Rasterline")
    fixtures.make_nsf(nes / "pixel_quest.nsf", songs=6, title="Pixel Quest")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--size", default="800x480")
    ap.add_argument("--out", type=Path, default=ROOT / "docs" / "screenshots")
    args = ap.parse_args()
    w, h = (int(v) for v in args.size.lower().split("x"))
    args.out.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp())
    music = tmp / "Music"
    build_library(music)
    cfg = Config(roots=[music], usb_mount_dirs=[], db_path=tmp / "demo.db", fullscreen=False, window_size=(w, h))
    app = App(cfg, output_cls=NullOutput, background_scan=False)
    app.scanner.scan(music)
    db, player = app.db, app.player

    # Some history and ratings so the browser has something to show.
    amiga = music / "Amiga" / "Demoscene"
    now = time.time()
    for i, (name, stars) in enumerate([("aurora_over_the_harbour.mod", 5), ("binary_sunrise.mod", 3),
                                        ("first_light.mod", 4), ("late_night_bbs.mod", None)]):
        sid = db.subsong_id(amiga / name, 0)
        db.set_rating(sid, stars) if stars else None
        db.record_play(sid, at=now - 3600 * (i * 7 + 2))
    db.set_rating(db.subsong_id(music / "C64" / "lighthouse_keeper.sid", 1), 5)
    pid = db.create_playlist("Late night coding")
    db.add_to_playlist(pid, player.ids_for([(amiga / "glass_rain.mod", None), (amiga / "first_light.mod", None),
                                            (music / "C64" / "lighthouse_keeper.sid", 1)]))
    db.add_to_playlist(db.create_playlist("Keygen classics"),
                       player.ids_for([(p, None) for p in sorted((music / "Keygen").iterdir())]))

    def frames(n=1):
        for _ in range(n):
            player.output.pump(1024)
            app.frame(1 / 60)

    def shot(name):
        frames()
        pygame.image.save(app.surface, str(args.out / f"{name}.png"))
        print(args.out / f"{name}.png")

    browser = app.top
    browser.open_folder(music)
    shot("browser-folders")
    browser.open_folder(amiga)
    browser.sort = "recent"
    browser.refresh()
    shot("browser-recent")
    browser.sort = "az"
    browser.open_folder(music / "C64")
    browser.expanded.add(str(music / "C64" / "lighthouse_keeper.sid"))
    browser.refresh()
    shot("browser-subsongs")
    browser.open_folder(amiga)
    browser.enter_select()
    for i in (1, 4, 6):
        browser.selected[browser.list.items[i].key] = browser.list.items[i]
    shot("browser-select")
    browser.exit_select()

    player.play_now(amiga / "aurora_over_the_harbour.mod")
    app.show_now_playing()
    frames(400)  # about 8.5 s in
    shot("now-playing-mod")
    player.play_now(music / "C64" / "lighthouse_keeper.sid", 1)
    frames(120)
    shot("now-playing-sid")
    app.pop()
    app.push(PlaylistsScreen(app))
    shot("playlists")
    app.pop()
    player.enqueue_paths([(amiga / "glass_rain.mod", None), (music / "NES" / "pixel_quest.nsf", 2)], next_up=False)
    app.push(QueueScreen(app))
    shot("queue")
    app.close()


if __name__ == "__main__":
    main()
