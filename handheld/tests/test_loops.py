"""The "Section loops for" entry in Now Playing's menu changes this tune's loops only.
Run: python3 handheld/tests/test_loops.py (TP_BIN picks another build)."""
import struct

from PIL import Image

from test_search import Player

# Now Playing's menu: Visualizer, Add to playlist, Add to queue, Clear rating, Section loops for.
LOOPS = "Y,DOWN,DOWN,DOWN,DOWN"


def make_ym(path, frames, loop_frame):
    head = b"YM5!LeOnArD!" + struct.pack(">IIHIHIH", frames, 0, 0, 2000000, 50, loop_frame, 0)
    path.write_bytes(head + b"Loop test\0Nobody\0\0" + bytes(16) * frames + b"End!")


def main() -> None:
    p = Player()
    folder = p.music / "Loops"
    folder.mkdir()
    make_ym(folder / "a_loop.ym", 500, 200)  # 10 s, the last 6 s loop
    make_ym(folder / "b_loop.ym", 500, 200)
    p.play("", p.music)  # index the new folder

    def length_crop(keys: str, passes: int) -> bytes:
        p.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('loop_passes', ?)", (str(passes),))
        p.db.commit()
        p.play("A," + keys, folder)
        shot = Image.open(p.data / "shot.bmp").convert("RGB")
        p.data.joinpath("shot.bmp").rename(p.data / f"loops-{passes}-{len(keys)}.bmp")
        return shot.crop((880, 680, 1024, 725)).tobytes()

    two, four, one = length_crop("", 2), length_crop("", 4), length_crop("", 1)
    assert len({two, four, one}) == 3
    assert length_crop(LOOPS + ",RIGHT,RIGHT,B", 2) == four, "two more loops"
    assert length_crop(LOOPS + ",LEFT,LEFT,LEFT,B", 2) == one, "none: plays once, stops at none"
    assert length_crop(LOOPS + ",A,A,A,A,A,B", 2) == one, "A wraps around after 5x"
    # The next tune, and coming back to this one, go by the setting again.
    assert length_crop(LOOPS + ",RIGHT,RIGHT,B,R1,L1", 2) == two
    print("ok")




def keep_modes() -> None:
    """Settings can keep the tracker view and the scrubber on for the next tune."""
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"

    def top_bar(keys: str, keep: int) -> bytes:
        p.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('keep_modes', ?)", (str(keep),))
        p.db.commit()
        p.play(keys, amiga)
        return Image.open(p.data / "shot.bmp").convert("RGB").crop((600, 0, 900, 50)).tobytes()

    on = top_bar("A,LPRESS,RPRESS", 0)  # both on: the badges are orange
    off = top_bar("A", 0)
    assert on != off
    assert top_bar("A,LPRESS,RPRESS,R1", 0) == off, "off for the next tune by default"
    assert top_bar("A,LPRESS,RPRESS,R1", 1) == on, "kept on"



def hold_start() -> None:
    """Start held on its own pauses or plays, from any screen."""
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"

    def button(keys: str) -> bytes:  # the play or pause sign at the bottom left of Now Playing
        p.play(keys, amiga)
        return Image.open(p.data / "shot.bmp").convert("RGB").crop((0, 680, 60, 730)).tobytes()

    playing = button("A")
    assert button("A,HOLDSTART") != playing
    assert button("A,HOLDSTART,HOLDSTART") == playing
    assert button("A,SELECT,HOLDSTART,START") != playing, "from the file manager too"


def hold_resets() -> None:
    """Holding the right stick in puts the tune back to its own speed and leaves the scrubber."""
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"

    def top_bar(keys: str) -> bytes:
        p.play(keys, amiga)
        return Image.open(p.data / "shot.bmp").convert("RGB").crop((600, 0, 900, 50)).tobytes()

    faster = top_bar("A,RPRESS,RRIGHT,RRIGHT,RPRESS")  # 127/125 bpm
    reset = top_bar("A,RPRESS,RRIGHT,RRIGHT,HOLDRPRESS")  # 125/125 bpm
    plain = top_bar("A,RPRESS,RPRESS")  # scrubbed once at its own speed: 125/125 bpm
    assert faster != reset and reset == plain


if __name__ == "__main__":
    main()
    keep_modes()
    hold_start()
    hold_resets()
    print("ok")
