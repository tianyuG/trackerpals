"""SID lengths: from HVSC's Songlengths.md5 when it lists the tune, otherwise
the tune ends after three seconds of quiet. Run: python3 handheld/tests/test_sid_length.py
(TP_BIN picks another build)."""
import hashlib
import os
import struct
import subprocess
import tempfile
from pathlib import Path

BIN = os.environ.get("TP_BIN", str(Path(__file__).resolve().parents[1] / "build" / "trackerpals-desktop"))


def beep_sid(path: Path, songs: int, hold_frames: int) -> None:
    """A PSID whose every subsong plays one short note, then nothing."""
    init = bytes([
        0xA9, 0x0F, 0x8D, 0x18, 0xD4,  # volume 15
        0xA9, 0x00, 0x8D, 0x00, 0x11,  # frame counter
        0xA9, 0x22, 0x8D, 0x00, 0xD4, 0x8D, 0x01, 0xD4,  # frequency
        0xA9, 0x09, 0x8D, 0x05, 0xD4,  # attack 0, decay 9
        0xA9, 0x00, 0x8D, 0x06, 0xD4,  # sustain 0, release 0
        0xA9, 0x11, 0x8D, 0x04, 0xD4,  # triangle, gate on
        0x60])
    play = bytes([
        0xEE, 0x00, 0x11, 0xAD, 0x00, 0x11, 0xC9, hold_frames, 0xD0, 0x05,
        0xA9, 0x10, 0x8D, 0x04, 0xD4,  # gate off
        0x60])
    code = init.ljust(0x40, b"\xea") + play
    head = bytearray(0x7C)
    head[0:4] = b"PSID"
    struct.pack_into(">HHHHHHHI", head, 4, 2, 0x7C, 0x1000, 0x1000, 0x1040, songs, 1, 0)
    head[0x16:0x16 + 4] = b"Beep"
    path.write_bytes(bytes(head) + code)


def seconds(path: Path, sub: int, cwd: Path) -> float:
    out = subprocess.run([BIN, "--peak", str(path), str(sub), "60"], cwd=cwd, capture_output=True, text=True,
                         env=dict(os.environ, TP_DATA=str(cwd / "data")), check=True).stdout
    return float(dict(l.split("=") for l in out.split())["seconds"])


def main() -> None:
    tmp = Path(tempfile.mkdtemp())
    sid = tmp / "beep.sid"
    beep_sid(sid, 2, 25)
    # Half a second of note and its decay, then three seconds of quiet.
    s = seconds(sid, 0, tmp)
    assert 3.0 < s < 5.5, s
    # Listed in Songlengths.md5 next to the program: that length wins.
    md5 = hashlib.md5(sid.read_bytes()).hexdigest()
    (tmp / "Songlengths.md5").write_text(f"[Database]\n; /beep.sid\n{md5}=0:10 0:01.500\n")
    assert abs(seconds(sid, 0, tmp) - 10) < 0.1
    assert abs(seconds(sid, 1, tmp) - 1.5) < 0.1
    print("ok")


if __name__ == "__main__":
    main()
