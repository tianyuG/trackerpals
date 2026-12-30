"""Checks what the Info screen reads from files: artists' notes and loop
points. Every file is built here, so the right answers are known.

    python handheld/tests/test_info.py            # uses handheld/build/trackerpals-desktop
    TP_BIN=/path/to/build python handheld/tests/test_info.py

Loop points in modules need libopenmpt 0.8, which the device builds use. Set
TP_OPENMPT_LOOPS=1 to check them; Debian and Ubuntu ship an older version.
"""

import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent.parent / "tests")]
import fixtures  # noqa: E402

BIN = os.environ.get("TP_BIN", str(HERE.parent / "build" / "trackerpals-desktop"))


def info(path, *args, loops=2):
    """What `trackerpals --info` prints: facts, and notes by heading."""
    out = subprocess.run([BIN, "--info", str(path), *args], capture_output=True, timeout=60,
                         env=dict(os.environ, TP_LOOPS=str(loops)))
    assert out.returncode == 0, out.stderr.decode()
    facts, notes, heading = {}, {}, None
    for line in out.stdout.decode().splitlines():
        if line.startswith("[") and line.endswith("]"):
            heading = line[1:-1]
            notes[heading] = []
        elif heading:
            notes[heading].append(line)
        else:
            k, v = line.split("=", 1)
            facts[k] = v
    return facts, notes


def close(got, want, slack=0.1):
    assert abs(float(got) - want) <= slack, f"got {got}, wanted {want}"


def make_mod(path, sample_names, jump_to=None):
    """Three positions of 64 rows at speed 6, tempo 125: 7.68 s each."""
    head = b"notes".ljust(20, b"\0")
    for i in range(31):
        name = sample_names[i] if i < len(sample_names) else b""
        n = 16 if i == 0 else 0
        head += name[:22].ljust(22, b"\0") + struct.pack(">HBBHH", n, 0, 48, 0, n or 1)
    head += bytes([3, 127, 0, 1, 2]) + bytes(125) + b"M.K."
    pats = bytearray(3 * 64 * 16)
    for p in range(3):
        for row in range(0, 64, 4):
            pats[p * 1024 + row * 16:p * 1024 + row * 16 + 4] = bytes([1, 0xAC, 0x10, 0])
    if jump_to is not None:
        pats[2 * 1024 + 63 * 16 + 4:2 * 1024 + 63 * 16 + 8] = bytes([0, 0, 0x0B, jump_to])
    path.write_bytes(head + bytes(pats) + bytes([0x40] * 16 + [0xC0] * 16))
    return path


def make_it(path, message):
    """One position with an empty pattern, and a song message."""
    msg = message.replace("\n", "\r").encode("cp437") + b"\0"  # IT files use the DOS character set
    head = b"IMPM" + b"message test".ljust(26, b"\0") + struct.pack("<H", 0x1004)
    head += struct.pack("<HHHHHHHH", 2, 0, 0, 1, 0x0214, 0x0200, 9, 1)
    head += bytes([128, 48, 6, 125, 128, 0]) + struct.pack("<HII", len(msg), 192 + 2 + 4, 0)
    head += bytes([32] * 64) + bytes([64] * 64)
    body = bytes([0, 255]) + struct.pack("<I", 198 + len(msg))
    pattern = struct.pack("<HHI", 64, 64, 0) + bytes(64)
    path.write_bytes(head + body + msg + pattern)
    return path


def make_vgm(path, intro, loop):
    """Silence for an SN76489: `intro` seconds, then a loop."""
    def wait(sec):
        n, out = int(sec * 44100), b""
        while n:
            k = min(n, 65535)
            out += b"\x61" + struct.pack("<H", k)
            n -= k
        return out
    a, b = wait(intro), wait(loop)
    h = bytearray(0x40)
    h[0:4] = b"Vgm "
    struct.pack_into("<I", h, 0x04, 0x40 + len(a) + len(b) + 1 - 4)
    struct.pack_into("<I", h, 0x08, 0x150)
    struct.pack_into("<I", h, 0x0C, 3579545)
    struct.pack_into("<I", h, 0x18, int((intro + loop) * 44100))
    struct.pack_into("<I", h, 0x1C, 0x40 + len(a) - 0x1C)
    struct.pack_into("<I", h, 0x20, int(loop * 44100))
    struct.pack_into("<I", h, 0x34, 0x40 - 0x34)
    path.write_bytes(bytes(h) + a + b + b"\x66")
    return path


def make_ym(path, frames, loop_frame, comment):
    head = b"YM5!LeOnArD!" + struct.pack(">IIHIHIH", frames, 0, 0, 2000000, 50, loop_frame, 0)
    path.write_bytes(head + b"Loop test\0Nobody\0" + comment + b"\0" + bytes(16) * frames + b"End!")
    return path


def make_mp3_comment(path):
    text = b"\x03eng\0Taped from the radio"
    frame = b"COMM" + struct.pack(">IH", len(text), 0) + text
    # MPEG-1 layer III, 128 kbit/s, 44100 Hz, silent frames of 417 bytes
    path.write_bytes(b"ID3\x03\0\0" + bytes([0, 0, len(frame) >> 7, len(frame) & 0x7F]) + frame
                     + (b"\xFF\xFB\x90\xC4" + bytes(413)) * 60)
    return path


def played(path, loops):
    """How many seconds of sound a tune gives before it ends."""
    out = subprocess.run([BIN, "--peak", str(path), "0", "300"], capture_output=True, timeout=60, text=True,
                         env=dict(os.environ, TP_LOOPS=str(loops)))
    assert out.returncode == 0, out.stderr
    return float(out.stdout.split("seconds=")[1])


def test_module_notes(tmp):
    _, notes = info(make_mod(tmp / "a.mod", [b"greetings to", b"   everyone at", b"", b"the party  "]))
    assert notes == {"Sample names": ["greetings to", "   everyone at", "", "the party"]}, notes
    _, notes = info(make_it(tmp / "a.it", "Hello!\n\n  caf\xe9 mix\n"))
    assert notes == {"Song message": ["Hello!", "", "  caf\xe9 mix"]}, notes


def test_module_loops(tmp):
    jump = make_mod(tmp / "jump.mod", [], jump_to=1)
    f, _ = info(jump, loops=1)
    close(f["duration"], 23.04)
    close(f["loop_start"], 7.68)
    close(f["loop_end"], 23.04)
    for n in (1, 2, 3):
        close(info(jump, loops=n)[0]["duration"], 7.68 + 15.36 * n)
        close(played(jump, n), 7.68 + 15.36 * n, 0.3)
    # Going back to the very start is what files say by default, so it doesn't count.
    plain = make_mod(tmp / "plain.mod", [])
    f, _ = info(plain, loops=3)
    close(f["loop_start"], 0)
    close(f["duration"], 23.04)
    close(played(plain, 3), 23.04, 0.3)


def test_vgm_loop(tmp):
    f, _ = info(make_vgm(tmp / "a.vgm", 4, 10))
    close(f["loop_start"], 4)
    close(f["loop_end"], 14)
    close(f["duration"], 27, 0.5)  # intro, two passes, fade
    close(info(tmp / "a.vgm", loops=1)[0]["duration"], 17, 0.5)
    close(info(tmp / "a.vgm", loops=3)[0]["duration"], 37, 0.5)
    f, _ = info(make_vgm(tmp / "b.vgm", 0, 10))
    close(f["loop_start"], 0)


def test_ym_loop_and_comment(tmp):
    f, notes = info(make_ym(tmp / "a.ym", 1000, 250, b"Ripped at 3 am"), loops=1)
    close(f["duration"], 20)
    for n in (1, 2, 3):
        close(played(tmp / "a.ym", n), 5 + 15 * n, 0.2)
    close(f["loop_start"], 5, 0.03)
    close(f["loop_end"], 20)
    assert notes == {"Comment": ["Ripped at 3 am"]}, notes
    f, _ = info(make_ym(tmp / "b.ym", 1000, 0, b""))
    close(f["loop_start"], 0, 0.03)


TRACK_LIST = """# @TITLE\tDemo Game\r
# @ARTIST\tDemo Soft\r
# @DATE\t\t1991\r
# @COMPOSER\tSome One\r
\r
tune.nsf::NSF,$02,Third, with a comma,54,45,5\r
tune.nsf::NSF,1,First,0:09,,0\r
tune.nsf::NSF,$01,Second,37,-,5,3\r
tune.nsf::NSF,$77,Not in the file,5\r
"""


def test_track_list(tmp):
    nsf = fixtures.make_nsf(tmp / "tune.nsf", songs=4, title="Raw")
    assert info(nsf)[0]["subsongs"] == "4"
    (tmp / "tune.m3u").write_text(TRACK_LIST, newline="")
    f, notes = info(nsf, "0")
    assert (f["subsongs"], f["title"], f["artist"]) == ("3", "Demo Game: Third, with a comma", "Some One"), f
    assert f["copyright"] == "1991 Demo Soft", f
    close(f["loop_start"], 9)
    close(f["duration"], 54 + 45 + 5)
    f, _ = info(nsf, "1")
    close(f["duration"], 9)
    f, _ = info(nsf, "2")
    close(f["loop_start"], 0)
    close(f["duration"], 37 * 2 + 5)  # the setting wins over the list's own count of 3
    close(info(nsf, "2", loops=1)[0]["duration"], 37 + 5)


def test_track_list_in_parts(tmp):
    nsf = fixtures.make_nsf(tmp / "tune.nsf", songs=4, title="Raw")
    (tmp / "02 Second.m3u").write_text("tune.nsf::NSF,2,Second,20")
    (tmp / "01 First.m3u").write_text("tune.nsf::NSF,1,First,10")
    (tmp / "other.m3u").write_text("other.nsf::NSF,1,Other,10\nplain/song.nsf\n")
    f, _ = info(nsf, "0")
    assert f["subsongs"] == "2" and f["title"].endswith("First"), f


def test_sid_has_no_loop(tmp):
    f, _ = info(fixtures.make_sid(tmp / "a.sid", songs=2, title="No loop"))
    assert float(f["loop_start"]) < 0


def test_mp3_comment(tmp):
    f, notes = info(make_mp3_comment(tmp / "a.mp3"))
    assert notes == {"Comment": ["Taped from the radio"]}, notes
    assert float(f["loop_start"]) < 0


def main():
    failed = 0
    for name, fn in list(globals().items()):
        if not name.startswith("test_"):
            continue
        if name == "test_module_loops" and not os.environ.get("TP_OPENMPT_LOOPS"):
            print("skip", name, "(set TP_OPENMPT_LOOPS=1 with libopenmpt 0.8)")
            continue
        with tempfile.TemporaryDirectory() as d:
            try:
                fn(Path(d))
                print("ok  ", name)
            except (AssertionError, KeyError) as e:
                failed += 1
                print("FAIL", name, e)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
