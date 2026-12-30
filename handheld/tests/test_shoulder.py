"""Drives the player with scripted buttons: L1/R1 and L2/R2, also with the screen off.
Run: python3 handheld/tests/test_shoulder.py (TP_BIN picks another build)."""
from test_search import Player


def main() -> None:
    p = Player()
    c64, amiga = p.music / "C64", p.music / "Amiga" / "Demoscene"
    sid, other = "lighthouse_keeper.sid", "rasterline.sid"  # 4 subsongs, then a single tune

    def play(keys: str, folder=c64) -> tuple:
        name = p.play(keys, folder)
        row = p.db.execute("SELECT s.subsong FROM queue q JOIN subsongs s ON s.id = q.subsong_id WHERE q.position = "
                           "(SELECT value FROM settings WHERE key = 'queue_position')").fetchone()
        return name, row and row[0]

    assert play("A")[0] == sid
    assert play("A,R1") == (other, 0), "past the other subsongs"
    assert play("A,R1,L1") == (sid, 0), "back to its first subsong"
    assert play("A,R1,L2") == (sid, 0), "L2 on a tune without subsongs"
    # From one picked subsong (the second), which queues only that file.
    pick = "RIGHT,DOWN,DOWN,A"
    assert play(pick) == (sid, 1)
    assert play(pick + ",R2") == (sid, 2)
    assert play(pick + ",L2") == (sid, 0)
    assert play(pick + ",L2,L2") == (sid, 0), "L2 stays in the file"
    assert play(pick + ",R2,R2,R2") == (sid, 3), "and so does R2"
    assert play(pick + ",R1") == (other, 0), "on to the next file of the folder"
    assert play(pick + ",R1,L1") == (sid, 0)

    names = sorted(f.name for f in amiga.iterdir())
    for right, left in (("R1", "L1"), ("R2", "L2")):
        assert play(f"A,{right},{right}", amiga)[0] == names[2]
        assert play(f"A,{right},{right},{left}", amiga)[0] == names[1]

    # With the screen off the first press only turns it on, unless the setting says so.
    assert play("A,POWER,R1", amiga)[0] == names[0]
    assert play("A,POWER,R1,R1", amiga)[0] == names[1]
    p.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('dark_skip', '1')")
    assert play("A,POWER,R1,R2", amiga)[0] == names[2]
    assert play("A,POWER,R1,R1,L1", amiga)[0] == names[1]
    assert play(pick + ",POWER,R2") == (sid, 2)
    assert play(pick + ",POWER,R1") == (other, 0)
    print("ok")


if __name__ == "__main__":
    main()
