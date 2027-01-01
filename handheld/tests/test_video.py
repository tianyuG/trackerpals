"""Records a short video from inside the player and reads the Matroska (MKV) file back.
Run: python3 handheld/tests/test_video.py (TP_BIN picks another build)."""
import io
import struct

from PIL import Image

from test_search import Player


def vint(data: bytes, at: int, keep_marker: bool):
    first = data[at]
    n = 1
    while not first & (0x80 >> (n - 1)):
        n += 1
    v = first if keep_marker else first & (0xFF >> n)
    for b in data[at + 1:at + n]:
        v = v << 8 | b
    return v, at + n


def elements(data: bytes, start: int, end: int):
    """(id, data start, size) of each EBML element between start and end."""
    while start < end:
        eid, at = vint(data, start, True)
        size, at = vint(data, at, False)
        yield eid, at, size
        start = at + size


def read_mkv(data: bytes):
    """Checks the layout; gives the video frames' (ms, JPEG) and the count of audio frames."""
    top = list(elements(data, 0, len(data)))
    assert [e[0] for e in top] == [0x1A45DFA3, 0x18538067], [hex(e[0]) for e in top]
    _, seg_at, seg_size = top[1]
    assert seg_at + seg_size == len(data), "segment size patched"
    kids = list(elements(data, seg_at, seg_at + seg_size))
    ids = [k[0] for k in kids]
    assert ids[0] == 0x114D9B74 and 0x1549A966 in ids and 0x1654AE6B in ids and 0x1C53BB6B in ids, [hex(i) for i in ids]
    info = next(k for k in kids if k[0] == 0x1549A966)
    duration = next(struct.unpack(">d", data[a:a + 8])[0] for i, a, n in elements(data, info[1], info[1] + info[2]) if i == 0x4489)
    frames, audio = [], 0
    for cid, at, size in kids:
        if cid != 0x1F43B675:
            continue
        base = 0
        for eid, a, n in elements(data, at, at + size):
            if eid == 0xE7:
                base = int.from_bytes(data[a:a + n], "big")
            elif eid == 0xA3:
                track = data[a] & 0x7F
                ms = base + struct.unpack(">h", data[a + 1:a + 3])[0]
                body = data[a + 4:a + n]
                if track == 1:
                    frames.append((ms, body))
                else:
                    audio += len(body) // 4
    return frames, audio, duration


def main() -> None:
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"
    p.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('screenshots', '2')")
    p.db.commit()
    # Start a tune, record about three seconds of Now Playing, stop.
    p.play("A,SCREENSHOT," + ",".join(["UP", "DOWN"] * 15) + ",SCREENSHOT", amiga)
    assert not (p.data / "screenshots").exists() or not any((p.data / "screenshots").iterdir()), "no screenshot"
    videos = sorted((p.data / "videos").iterdir())
    assert len(videos) == 1 and videos[0].suffix == ".mkv", videos
    shown, audio, duration = read_mkv(videos[0].read_bytes())
    pictures = [pic for _, pic in shown]
    times = [ms for ms, _ in shown]
    assert times == sorted(times) and len(pictures) >= 20, times
    seconds = duration / 1000
    assert seconds > 1.5 and abs(audio / 48000 - seconds) < 0.5, (audio, seconds)
    first = Image.open(io.BytesIO(pictures[0]))
    assert first.format == "JPEG" and first.size == Image.open(p.data / "shot.bmp").size, first.size
    # The red REC mark is on the screen but not in the video.
    last = Image.open(io.BytesIO(pictures[-1])).convert("RGB")
    w = last.width
    strip = last.crop((w // 2 - 120, 0, w // 2 + 120, 60))
    px = strip.tobytes()
    reds = sum(1 for i in range(0, len(px), 3) if px[i] > 200 and px[i + 1] < 120 and px[i + 2] < 120)
    assert reds < 20, reds
    scrubbing(p, amiga)
    print("ok")


def scrubbing(p: Player, folder) -> None:
    """Rows stepped with the scrubber don't make the tracker view flash: no
    empty frames, no loudness bars coming and going."""
    for v in (p.data / "videos").iterdir():
        v.unlink()
    p.play("A,DOWN,UP,RPRESS,SCREENSHOT," + ",".join(["RDOWN"] * 15 + ["RUP"] * 15) + ",SCREENSHOT", folder)
    shown, _, _ = read_mkv(next((p.data / "videos").iterdir()).read_bytes())
    pictures = [pic for _, pic in shown]
    assert len(pictures) > 10, len(pictures)  # fewer under an emulator
    blank, last, jumps = 0, None, 0
    for pic in pictures:
        lanes = Image.open(io.BytesIO(pic)).convert("L").crop((0, 240, 1024, 670)).tobytes()[::7]
        blank += sum(1 for b in lanes if b > 100) < 50
        mean = sum(lanes) / len(lanes)
        jumps += last is not None and abs(mean - last) > 3
        last = mean
    assert blank == 0 and jumps == 0, (blank, jumps)


if __name__ == "__main__":
    main()
