"""Records a short video from inside the player and reads the AVI file back.
Run: python3 handheld/tests/test_video.py (TP_BIN picks another build)."""
import io
import struct

from PIL import Image

from test_search import Player


def chunks(data: bytes, start: int, end: int):
    while start + 8 <= end:
        cid, size = data[start:start + 4], struct.unpack("<I", data[start + 4:start + 8])[0]
        yield cid, start + 8, size
        start += 8 + size + (size & 1)


def main() -> None:
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"
    p.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('screenshots', '2')")
    p.db.commit()
    # Start a tune, record about three seconds of Now Playing, stop.
    p.play("A,SCREENSHOT," + ",".join(["UP", "DOWN"] * 15) + ",SCREENSHOT", amiga)
    assert not (p.data / "screenshots").exists() or not any((p.data / "screenshots").iterdir()), "no screenshot"
    videos = sorted((p.data / "videos").iterdir())
    assert len(videos) == 1 and videos[0].suffix == ".avi", videos
    data = videos[0].read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"AVI ", data[:12]
    assert struct.unpack("<I", data[4:8])[0] == len(data) - 8
    top = {cid: (at, size) for cid, at, size in chunks(data, 12, len(data))}
    assert b"idx1" in top, list(top)
    frames = struct.unpack("<I", data[48:52])[0]
    movi_at = data.index(b"movi")
    video, audio, pictures = 0, 0, []
    for cid, at, size in chunks(data, movi_at + 4, top[b"idx1"][0] - 8):
        if cid == b"00dc":
            video += 1
            if size:
                pictures.append(data[at:at + size])
        elif cid == b"01wb":
            audio += size // 4
    assert video == frames and frames >= 45, (video, frames)
    seconds = frames / 30
    assert abs(audio / 48000 - seconds) < 0.5, (audio, seconds)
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
    data = next((p.data / "videos").iterdir()).read_bytes()
    pictures, at = [], data.index(b"movi") + 4
    for cid, start, size in chunks(data, at, data.index(b"idx1")):
        if cid == b"00dc" and size:
            pictures.append(data[start:start + size])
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
