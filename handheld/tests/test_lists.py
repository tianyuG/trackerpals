"""Drives the player with scripted buttons: the left stick's Add to playlist and
Add to queue menus, ticking and turning tunes off in the queue, sorting a group,
and the keyboard that asks for a playlist's name.
Run: python3 handheld/tests/test_lists.py (TP_BIN picks another build)."""
from test_search import Player, TYPE_GL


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

    # X in Playlists asks for a name. The shift key (two rows below Q) is for
    # one letter; A held on it is caps lock, which a press ends. The digits
    # shift to marks, L2 moves the cursor and the space key types a space.
    shift, back = "DOWN,DOWN", "UP,UP"
    keys = (f"{shift},A,{back},A,A,{shift},HOLDA,{back},A,A,{shift},A,{back},A,{shift},A,UP,{back},A,L2,"
            "DOWN,DOWN,DOWN" + ",RIGHT" * 8 + ",A,Y")
    play("Y,DOWN,A,X" + ",B" * 10 + "," + keys, music)
    assert "QqQQq ." in playlists(), playlists()
    # L1 is shift (one capital; again, none) and R1 a space.
    play("Y,DOWN,A,X" + ",B" * 10 + ",L1,A,A,R1,R1,L1,L1,A,Y", music)
    assert "Qq q" in playlists(), playlists()
    db.execute("DELETE FROM playlists WHERE name = 'Qq q'")
    db.commit()
    # Hold Y gives up on the name, after asking: No keeps the keyboard, Yes leaves.
    count = len(playlists())
    play("Y,DOWN,A,X,HOLDY,A", music)
    assert len(playlists()) == count, "cancelled"
    play("Y,DOWN,A,X,HOLDY,DOWN,A,Y", music)
    assert len(playlists()) == count + 1, "No goes back to the keyboard"
    db.execute("DELETE FROM playlists WHERE id = (SELECT MAX(id) FROM playlists)")
    db.commit()
    # Every Add to playlist menu ends with New playlist.
    play("DOWN,DOWN,LLEFT,DOWN,DOWN,A,Y", amiga)
    assert playlists()["Playlist 2"] == [tunes[2]], playlists()

    # In the menu, the way that opened it runs the highlighted entry (Play now
    # here) and the other way closes it.
    assert play("DOWN,DOWN,DOWN,LRIGHT,LRIGHT", amiga) == tunes[3]
    assert play("DOWN,DOWN,LRIGHT,LLEFT,A", amiga) == tunes[2]
    before = len(playlists()["Playlist 1"])
    play("DOWN,DOWN,DOWN,DOWN,LLEFT,LLEFT", amiga)
    assert len(playlists()["Playlist 1"]) == before + 1, "left again adds to the highlighted playlist"
    # Now Playing: the left stick doesn't change the stars.
    db.execute("UPDATE subsongs SET rating = NULL")
    db.commit()
    play("A,START,LUP,LDOWN,LUP", amiga)
    assert db.execute("SELECT COUNT(*) FROM subsongs WHERE rating IS NOT NULL").fetchone()[0] == 0

    # Play last goes at the end of the block playing: the other subsongs of
    # the file, not the end of the folder. Play next goes right after.
    lk = [f"lighthouse_keeper.sid#{i}" for i in range(4)]
    to_ahx = "RIGHT,DOWN,DOWN,A,SELECT,LEFT,LEFT,UP,UP,UP,LRIGHT"
    play(to_ahx + ",DOWN,DOWN,A", c64)
    assert queue() == lk + ["karma.ahx", "sunspots.hvl", "rasterline.sid"], queue()
    play(to_ahx + ",DOWN,A", c64)
    assert queue() == lk[:2] + ["karma.ahx", "sunspots.hvl"] + lk[2:] + ["rasterline.sid"], queue()

    # Ticked tunes go in the order the file manager shows them (Z-A here; the
    # highlight stays on the first file, now the last row).
    play("R2,X,DOWN,DOWN,X,LRIGHT,DOWN,DOWN,A", amiga)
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
    play("A,FN1,RIGHT,DOWN,L2,X,DOWN,A,L2", amiga)
    assert column("off")[1:4] == [1, 1, 0], "A ticks too once ticking; L2 needs ticks"
    # Hold Y removes the row; Y opens the queue's menu, which B closes again.
    play("A,FN1,RIGHT,DOWN,DOWN,DOWN,Y,B,HOLDY", amiga)
    assert queue() == tunes[:3] + tunes[4:], queue()
    # With tunes ticked, Y opens the actions: Turn off, Turn on, Remove.
    play("A,FN1,RIGHT,DOWN,X,DOWN,X,Y,DOWN,DOWN,A", amiga)
    assert queue() == [tunes[0]] + tunes[3:], queue()
    # Hold Y with Up/Down ticks a range in the file manager too.
    play("X,YDOWN,DOWN,DOWN,YUP,LRIGHT,DOWN,DOWN,A", amiga)
    assert queue() == tunes[:3], queue()
    # The same menu from Y with ticks; Play now plays them.
    assert play("DOWN,X,DOWN,X,Y,A,A", amiga) == tunes[1]
    assert queue() == tunes[1:3], queue()
    # Hold X: info from the queue.
    play("A,FN1,RIGHT,DOWN,HOLDX,B,B,R1", amiga)

    # R2 inside an open group sorts it; five times is back to how it was.
    play("A,FN1,RIGHT,DOWN,R2", amiga)
    assert set(column("sort")) == {1}
    titles = [db.execute("SELECT t.title FROM subsongs s JOIN tracks t ON t.id = s.track_id WHERE s.id = ?", (i,)).fetchone()[0]
              for i in column("subsong_id")]
    assert titles == sorted(titles, key=str.lower), titles
    play("A,FN1,RIGHT,DOWN" + ",R2" * 5, amiga)
    assert queue() == tunes and set(column("sort")) == {0}, queue()
    play("A,FN1,R2", amiga)
    assert set(column("sort")) == {0}, "not on the group's own row"

    # The lists that fill themselves from play history.
    db.execute("DELETE FROM plays")
    sid = {n: db.execute("SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id WHERE l.path = ?",
                         (str(amiga / n),)).fetchone()[0] for n in tunes[:3]}
    for n, times in ((tunes[0], 3), (tunes[1], 1), (tunes[2], 2)):
        for k in range(times):
            db.execute("INSERT INTO plays(subsong_id, played_at) VALUES (?, ?)", (sid[n], 1000 + k + 10 * tunes.index(n)))
    db.commit()
    lists = "HOLDFN1" + ",DOWN" * 3  # held FN1 opens Playlists; past the star lists
    for down, want in ((0, tunes[0]), (1, tunes[2]), (3, tunes[1])):  # most played, recently played, played once
        assert play(lists + ",DOWN" * down + ",A,A", music) == want, down
    assert play(lists + ",DOWN,DOWN,A,A", music) not in tunes[:3], "never played"
    # In search the key left of Z is "one character or none".
    assert play(f"FN2,{TYPE_GL},RDOWN,RRIGHT,RPRESS,LPRESS", amiga) == "glass_rain.mod"
    g_maybe_l = "RDOWN" + ",RRIGHT" * 4 + ",RPRESS,RDOWN" + ",RLEFT" * 4 + ",RPRESS,RUP" + ",RIGHT" * 8 + ",A"
    assert play(f"FN2,{g_maybe_l},LPRESS", amiga) == "glass_rain.mod", "g?l"
    # Now Playing: the scrubber and the tracker view, engaged and left again.
    assert play("A,START,RPRESS,RDOWN,RDOWN,RUP,RRIGHT,RLEFT,RPRESS,LPRESS,LUP,LDOWN,LDOWN,LRIGHT,LLEFT,LPRESS,HOLDLPRESS", amiga) == tunes[0]
    # In info, L2/R2 switch between the tabs like Left/Right.
    play("A,HOLDX,R2,L2,R2,B", amiga)
    print("ok")


if __name__ == "__main__":
    main()
