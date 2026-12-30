"""Drives the player with scripted buttons: the left stick's Add to playlist and
Add to queue menus, ticking and turning tunes off in the queue, sorting a group,
and the keyboard that asks for a playlist's name.
Run: python3 handheld/tests/test_lists.py (TP_BIN picks another build)."""
from test_search import Player


def main() -> None:
    p = Player()
    db, play, music = p.db, p.play, p.music
    amiga = music / "Amiga" / "Demoscene"
    c64 = music / "C64"
    tunes = sorted(f.name for f in amiga.iterdir())

    def name_of(subsong_id: int) -> str:
        row = db.execute("SELECT l.path, s.subsong FROM subsongs s JOIN locations l ON l.track_id = s.track_id WHERE s.id = ?",
                         (subsong_id,)).fetchone()
        name = row[0].rsplit("/", 1)[1]
        return f"{name}#{row[1]}" if name.endswith(".sid") and "lighthouse" in name else name

    def queue() -> list:
        return [name_of(r[0]) for r in db.execute("SELECT subsong_id FROM queue ORDER BY position")]

    def column(name: str) -> list:
        return [r[0] for r in db.execute(f"SELECT {name} FROM queue ORDER BY position")]

    def playlists() -> dict:
        out = {}
        for pid, name in db.execute("SELECT id, name FROM playlists ORDER BY id"):
            out[name] = [name_of(r[0]) for r in db.execute(
                "SELECT subsong_id FROM playlist_items WHERE playlist_id = ? ORDER BY position", (pid,))]
        return out

    # No playlist yet: the menu offers a new one, which asks for a name.
    play("LLEFT,A,Y", amiga)
    assert playlists() == {"Playlist 1": [tunes[0]]}, playlists()
    play("DOWN,LLEFT,A", amiga)
    assert playlists() == {"Playlist 1": [tunes[0], tunes[1]]}, "added to the one there is"

    # X in Playlists asks for a name. Shift is for one letter, held L2 is caps
    # lock, the digits shift to marks, L1 moves the cursor and R2 is a space.
    play("Y,DOWN,A,X" + ",B" * 10 + ",L2,A,A,HOLDL2,A,A,L2,UP,L2,A,L1,R2,Y", music)
    assert "QqQQ ." in playlists(), playlists()

    # Pushing the stick again jumps to the top or bottom of the list.
    assert play("DOWN,DOWN,LRIGHT,LRIGHT,A", amiga) == tunes[-1]
    assert play("DOWN,DOWN,LLEFT,LLEFT,A", amiga) == tunes[0]

    # Play last goes at the end of the block playing: the other subsongs of
    # the file, not the end of the folder. Play next goes right after.
    lk = [f"lighthouse_keeper.sid#{i}" for i in range(4)]
    to_ahx = "RIGHT,DOWN,DOWN,A,SELECT,LEFT,LEFT,UP,UP,UP,LRIGHT"
    play(to_ahx + ",DOWN,A", c64)
    assert queue() == lk + ["karma.ahx", "sunspots.hvl", "rasterline.sid"], queue()
    play(to_ahx + ",A", c64)
    assert queue() == lk[:2] + ["karma.ahx", "sunspots.hvl"] + lk[2:] + ["rasterline.sid"], queue()

    # Ticked tunes go in the order the file manager shows them (Z-A here; the
    # highlight stays on the first file, now the last row).
    play("SELECT,X,DOWN,DOWN,X,LRIGHT,DOWN,A", amiga)
    rev = sorted(tunes, reverse=True)
    assert queue() == [rev[1], rev[-1]], queue()
    db.execute("UPDATE settings SET value = '0' WHERE key = 'sort'")
    db.commit()

    # In the queue: X ticks, Y held with the D-pad ticks a range, L2 turns them
    # off. A tune that is off is passed over.
    assert play("A,FN1,RIGHT,DOWN,X,YDOWN,DOWN,DOWN,YUP,L2,B,R1", amiga) == tunes[4]
    assert column("off") == [0, 1, 1, 1, 0, 0, 0, 0, 0], column("off")
    play("A,FN1,RIGHT,DOWN,X,DOWN,X,L2,X,UP,X,R2", amiga)
    assert not any(column("off")), "R2 turns them on again; L2 ended the ticking"
    play("A,FN1,RIGHT,DOWN,L2,X,L2,DOWN,X,UP,X,A", amiga)
    assert column("off")[1:3] == [0, 1], "A turns each ticked one the other way; L2 needs ticks"
    # Y removes the row, or the ticked ones.
    play("A,FN1,RIGHT,DOWN,X,DOWN,X,Y", amiga)
    assert queue() == [tunes[0]] + tunes[3:], queue()

    # A right stick press inside an open group sorts it; five times is back to how it was.
    play("A,FN1,RIGHT,DOWN,RPRESS", amiga)
    assert set(column("sort")) == {1}
    titles = [db.execute("SELECT t.title FROM subsongs s JOIN tracks t ON t.id = s.track_id WHERE s.id = ?", (i,)).fetchone()[0]
              for i in column("subsong_id")]
    assert titles == sorted(titles, key=str.lower), titles
    play("A,FN1,RIGHT,DOWN" + ",RPRESS" * 5, amiga)
    assert queue() == tunes and set(column("sort")) == {0}, queue()
    play("A,FN1,RPRESS", amiga)
    assert set(column("sort")) == {0}, "not on the group's own row"
    print("ok")


if __name__ == "__main__":
    main()
