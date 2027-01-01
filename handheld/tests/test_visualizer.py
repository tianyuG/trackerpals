"""Runs every visualizer effect that ships with the app, and a few broken or
unusual ones, in the desktop build. Needs a display (xvfb-run) with OpenGL ES.

    xvfb-run -s "-screen 0 1024x768x24" python3 handheld/tests/test_visualizer.py

TP_SHOTS=folder keeps the pictures as BMP files. TP_NO_GME=1 leaves out the
tunes that need Game_Music_Emu, for a machine without a working copy.
The NSF needs version 0.6.4 or later.
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "tools"), str(HERE.parent.parent / "tests")]
from fixtures import make_nsf  # noqa: E402
from screenshots import FONTS, demo_mod  # noqa: E402

BIN = os.environ.get("TP_BIN", str(HERE.parent / "build" / "trackerpals-desktop"))
SHADERS = HERE.parent / "app" / "TrackerPals" / "shaders"
SHOTS = os.environ.get("TP_SHOTS")

HEAD = '/*{"INPUTS": [{"NAME": "wave", "TYPE": "audio", "MAX": 64}, {"NAME": "fft", "TYPE": "audioFFT", "MAX": 4}%s]%s}*/\n'

OWN = {
    # name: (source, text the log must have, or None when it should run)
    "sizes": (HEAD % ("", ', "PASSES": [{"TARGET": "small", "WIDTH": "floor($WIDTH / 4) + 1", "HEIGHT": "16"}, {}]')
              + "void main() {\n"
                "  bool ok = IMG_SIZE(wave) == vec2(64.0, 2.0) && IMG_SIZE(fft).x == 4.0 && IMG_SIZE(small) == vec2(129.0, 16.0);\n"
                "  gl_FragColor = PASSINDEX == 0 ? vec4(1.0) : ok ? IMG_PIXEL(small, vec2(3.5, 2.5)) * vec4(0.0, 1.0, 0.0, 1.0)\n"
                "                                                 : vec4(1.0, 0.0, 0.0, 1.0);\n}\n", None),
    # the title starts at the left, in rows 48 pixels high
    "message": ('/*{"INPUTS": [{"NAME": "message", "TYPE": "image"}]}*/\nvoid main() {\n  float ink = 0.0;\n'
                "  for (int i = 0; i < 96; i++) ink += IMG_PIXEL(message, vec2(0.5 + mod(float(i), 24.0), 14.5 + 6.0 * floor(float(i) / 24.0))).r;\n"
                "  bool ok = IMG_SIZE(message).x > 500.0 && IMG_SIZE(message).x <= 1536.0 && mod(IMG_SIZE(message).y, 48.0) == 0.0 && ink > 3.0;\n"
                "  gl_FragColor = ok ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);\n}\n", None),
    # effects move with music, and stand still without
    "moving": (HEAD % ("", "") + "void main() { gl_FragColor = TIME > 0.3 && TIMEDELTA > 0.0 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0); }\n", None),
    "paused": (HEAD % ("", "") + "void main() { gl_FragColor = TIMEDELTA == 0.0 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0); }\n", None),
    "silent": (HEAD % ("", "") + "void main() { gl_FragColor = TIME == 0.0 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0); }\n", None),
    "syntax": (HEAD % ("", "") + "void main() {\n  gl_FragColor = vec4(nothing);\n}\n", "nothing"),
    "json": ('/*{"INPUTS": [}*/\nvoid main() { gl_FragColor = vec4(1.0); }\n', "JSON header has a mistake near line 1"),
    "picture": (HEAD % (', {"NAME": "inputImage", "TYPE": "image"}', "") + "void main() { gl_FragColor = vec4(1.0); }\n",
                "changes a picture or video"),
    "header": ("void main() { gl_FragColor = vec4(1.0); }\n", "must start with"),
}
OWN["font"] = OWN["message"]  # the same with a font next to the effect
# A bitmap font of red blocks, with capitals only: nothing but red, or see-through.
OWN["bitmap"] = ('/*{"INPUTS": [{"NAME": "message", "TYPE": "image"}, {"NAME": "message_colored", "TYPE": "bool"}]}*/\nvoid main() {\n'
                 "  vec4 first = IMG_PIXEL(message, vec2(8.5, 24.5)), gap = IMG_PIXEL(message, vec2(IMG_SIZE(message).x - 8.5, 24.5));\n"
                 "  bool ok = message_colored && first == vec4(1.0, 0.0, 0.0, 1.0) && gap == vec4(0.0);\n"
                 "  gl_FragColor = ok ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);\n}\n", None)


def make_bitmap_font(folder: Path):
    """A to Z, 8 by 8 pixels each, with one empty column in between."""
    red, key, mark = b"\0\0\xff", b"\xff\0\xff", b"\xff\xff\xff"  # blue first
    w = 26 * 9
    rows = [(red * 8 + key) * 26] * 8 + [(mark + key * 8) * 26]  # bottom row first
    px = b"".join(r + b"\0" * (-len(r) % 4) for r in rows)
    (folder / "red.bmp").write_bytes(b"BM" + struct.pack("<IIIIiiHHIIiiII", 54 + len(px), 0, 54, 40, w, 9, 1, 24, 0, len(px), 0, 0, 0, 0) + px)
    (folder / "red.txt").write_text("ABCDEFGHIJKLMNOPQRSTUVWXYZ")


# Shows what an effect gets: red is the number of channels / 16, green and blue two of the levels.
CHANNELS = ('/*{"INPUTS": [{"NAME": "channels", "TYPE": "image"}]}*/\nvoid main() {\n'
            "  gl_FragColor = vec4(IMG_SIZE(channels).x / 16.0, IMG_PIXEL(channels, vec2(%d.5, 0.5)).r,\n"
            "                      IMG_PIXEL(channels, vec2(%d.5, 0.5)).r, 1.0);\n}\n")


def make_vgm(path: Path):
    """One steady square wave, for ten seconds."""
    commands = bytes([0x50, 0x8E, 0x50, 0x0F, 0x50, 0x90, 0x50, 0xBF, 0x50, 0xDF, 0x50, 0xFF]) + bytes([0x61, 0x44, 0xAC]) * 10 + b"\x66"
    header = bytearray(0x40)
    header[0:4] = b"Vgm "
    struct.pack_into("<IIIIIII", header, 4, 0x40 + len(commands) - 4, 0x150, 3579545, 0, 0, 441000, 0)
    struct.pack_into("<I", header, 0x34, 0x0C)
    path.write_bytes(bytes(header) + commands)


# Tunes without levels of their own from the library that plays them.
TUNES = {
    # an NSF whose first channel plays and whose second doesn't
    "nsf": (make_nsf, (0, 1), lambda count, a, b: count == 5 and a > 0.3 and b < 0.1),
    # no channels to be had: slices of the spectrum
    "vgm": (make_vgm, (3, 4), lambda count, a, b: count == 8 and max(a, b) > 0.5),
}
for kind, (_, pair, _) in TUNES.items():
    OWN[kind] = (CHANNELS % pair, None)


def make_silent(path: Path):
    """A tune that plays, but whose samples are all zero."""
    demo_mod(path, "silence", seed=3)
    song = path.read_bytes()
    path.write_bytes(song[:1084 + 2 * 1024] + bytes(len(song) - 1084 - 2 * 1024))


def run(tmp: Path, music: Path, name: str, es2: bool, scale: int = 1):
    data = tmp / f"{name}-{es2}-{scale}"
    (data / "shaders").mkdir(parents=True)
    if name in OWN:
        (data / "shaders" / f"{name}.fs").write_text(OWN[name][0])
    if name == "font":
        shutil.copy(FONTS / "IosevkaTerm-Italic.ttf", data / "shaders")
    if name == "bitmap":
        make_bitmap_font(data / "shaders")
    import sqlite3
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", TP_DATA=str(data), TP_FONTS=str(FONTS), TP_SHADERS=str(SHADERS),
               SDL_RENDER_DRIVER="opengles2", TP_SCREENSHOT=str(data / "shot.bmp"))
    subprocess.run([BIN, str(music)], env=dict(env, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software"), check=True,
                   capture_output=True, timeout=60)  # makes the database
    db = sqlite3.connect(data / "trackerpals.db")
    db.executemany("INSERT OR REPLACE INTO settings(key, value) VALUES (?, ?)",
                   [("viz_effect", name), ("viz_scale", str(scale)), ("last_folder", str(music))])
    db.commit()
    db.close()
    if es2:
        env["TP_GLES2"] = "1"
    # The tune, its menu, Visualizer, then hide the frame rate.
    keys, frames = ("A,Y,A,X,A", "200") if name == "paused" else ("A,Y,A,X", "90")
    out = subprocess.run([BIN, str(music)], env=dict(env, TP_KEYS=keys, TP_FRAMES=frames), capture_output=True, text=True,
                         timeout=100)
    assert out.returncode == 0, out.stderr
    bmp = (data / "shot.bmp").read_bytes()
    if SHOTS:
        Path(SHOTS, f"{name}-es{2 if es2 else 3}-{scale}.bmp").write_bytes(bmp)
    offset, w, h, bpp = struct.unpack_from("<10xI4xii2xH", bmp)
    pitch = (w * bpp // 8 + 3) // 4 * 4
    # The middle half of the picture, away from the text.
    rows = [bmp[offset + y * pitch + w // 4 * 3: offset + y * pitch + w * 3 // 4 * 3] for y in range(h // 4, h * 3 // 4)]
    return out.stderr, b"".join(rows)


def check(job):
    tmp, music, name, es2, scale = job
    log, px = run(tmp, music, name, es2, scale)
    assert "visualizer: OpenGL ES" in log, log
    wanted = OWN[name][1] if name in OWN else None
    if wanted:
        assert wanted in log, f"{name}: {log}"
    else:
        assert log.count(".fs: ") == 0, f"{name}: {log}"
        mean = sum(px) / len(px)
        if name in TUNES:
            count, a, b = round(px[2] / 255 * 16), px[1] / 255, px[0] / 255
            assert TUNES[name][2](count, a, b), f"{name}: {count} channels, levels {a:.2f} and {b:.2f}\n{log}"
        elif name in ("sizes", "message", "font", "bitmap", "moving", "paused", "silent"):
            assert px[1] == 255 and px[2] == 0, f"{name}: not green: {px[:3]}"
        else:
            assert 1 < mean < 200, f"{name}: average brightness {mean:.1f}"
    return f"ok  {name}  ES {2 if es2 else 3}  {(25, 50, 75, 100)[scale]}%"


def main() -> None:
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        music = tmp / "Music"
        music.mkdir()
        demo_mod(music / "a.mod", "visualizer test", seed=3)
        names = sorted(p.stem for p in SHADERS.glob("*.fs"))
        assert names, SHADERS
        jobs = [(tmp, music, n, es2, 1) for n in names + sorted(set(OWN) - set(TUNES) - {"silent"}) for es2 in (False, True)]
        jobs += [(tmp, music, names[0], False, 3), (tmp, music, names[1], False, 0)]
        (tmp / "silent").mkdir()
        make_silent(tmp / "silent" / "a.mod")
        jobs.append((tmp, tmp / "silent", "silent", False, 1))
        for kind, (make, _, _) in ({} if os.environ.get("TP_NO_GME") else TUNES).items():
            folder = tmp / kind
            folder.mkdir()
            make(folder / f"a.{kind}")
            jobs.append((tmp, folder, kind, False, 1))
        with ThreadPoolExecutor(4) as pool:
            results = [(job, pool.submit(check, job)) for job in jobs]
            failed = 0
            for job, result in results:
                try:
                    print(result.result())
                except AssertionError as e:
                    failed += 1
                    print(f"FAIL  {job[2]}: {e}")
        sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
