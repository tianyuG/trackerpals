"""Drives the player with scripted buttons: playlists, hidden files and folding in the queue.
Run: python3 handheld/tests/test_queue.py (TP_BIN picks another build)."""
from test_search import Player


def main() -> None:
    p = Player()
    db, play = p.db, p.play
    amiga = p.music / "Amiga" / "Demoscene"
    names = sorted(f.name for f in amiga.iterdir())
    ids = {n: db.execute("SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id WHERE l.path = ?",
                         (str(amiga / n),)).fetchone()[0] for n in names}
    order = [names[i] for i in (5, 2, 7, 0, 3)]
    db.execute("INSERT INTO playlists(id, name, created_at) VALUES (1, 'Mix', 0)")
    for i, n in enumerate(order):
        db.execute("INSERT INTO playlist_items(playlist_id, subsong_id, position) VALUES (1, ?, ?)", (ids[n], i))
    db.commit()

    def queue() -> list:
        return db.execute("SELECT subsong_id, grp, folder FROM queue ORDER BY position").fetchall()

    # The file manager's menu, Playlists, past the seven lists that fill themselves, Mix.
    mix = "Y,DOWN,A," + "DOWN," * 7 + "A,"
    for start in (0, 2):
        assert play(mix + "DOWN," * start + "A", p.music) == order[start]
        q = queue()
        assert [r[0] for r in q] == [ids[n] for n in order], "the whole playlist, in its order"
        assert len({r[1] for r in q}) == 1 and q[0][1] and q[0][2] == "playlist://Mix", "as one group"
    at_third = mix + "DOWN,DOWN,A"
    assert play(at_third + ",R1", p.music) == order[3]
    assert play(at_third + ",L1", p.music) == order[1]

    # A subsong picked while a list plays: L1 and R1 stay in its folder, then the list goes on.
    c64 = p.music / "C64"
    pick = "RIGHT,DOWN,DOWN,DOWN,A"  # the third of four
    for grouped in (False, True):
        for keys, want in (("", "lighthouse_keeper.sid"), (",R1", "rasterline.sid"), (",R1,L1", "lighthouse_keeper.sid")):
            play(at_third, p.music)
            if not grouped:  # as "Add to queue" leaves them
                db.execute("UPDATE queue SET grp = 0, folder = ''")
                db.commit()
            assert play(pick + keys, c64, True) == want, (grouped, keys)
            q = queue()
            at = [i for i, r in enumerate(q) if r[2] == str(c64)]
            assert len(at) >= 5 and at == list(range(at[0], at[-1] + 1)), "the folder is one group"
            assert at[0] == 3, ("after the tune that was playing", grouped, keys, q)
            assert [r[0] for r in q if r[2] != str(c64)] == [ids[n] for n in order], "the list stays"
    assert play(pick + ",R2,R1", c64) == "rasterline.sid"
    # From the last file on, back to the list where it was; the same way back.
    files = sorted(f.name for f in c64.iterdir())
    to_last = pick + ",R1" * (len(files) - 1 - files.index("lighthouse_keeper.sid"))
    for keys, want in (("", files[-1]), (",R1", order[3]), (",R1,R1", order[4]), (",R1,L1", files[-1])):
        play(at_third, p.music)
        assert play(to_last + keys, c64, True) == want, keys
    # L1 from the second file goes to the first.
    down = "DOWN," * (len(files) - 1)
    play(at_third, p.music)
    assert play(down + "A,L1", c64, True) == files[-2]
    # The folder is in the queue already: it moves to the new place.
    play(at_third, p.music)
    play("A", c64, True)
    assert play(mix + "DOWN,A", p.music, True) == order[1]
    assert play(to_last + ",R1", c64, True) == order[2], "on after the second tune now"
    assert [r[0] for r in queue() if r[2] != str(c64)] == [ids[n] for n in order]
    # Unfolding the second part of the list stays on it: its first tune is the next row.
    play(at_third, p.music)
    assert play("A,FN1,DOWN,RIGHT,DOWN,A", c64, True) == order[3]

    # Expanding what is playing goes to the tune, so the next row is the next tune.
    assert play(at_third + ",FN1,RIGHT,DOWN,A", p.music) == order[3]
    assert play(at_third + ",FN1,RIGHT,UP,A", p.music) == order[1]
    assert play(at_third + ",FN1,RIGHT,LEFT,RIGHT,DOWN,A", p.music) == order[3], "again after collapsing"

    # A hidden tune has no row, but stays in the queue for when it is unhidden.
    db.execute("UPDATE tracks SET hidden = 1 WHERE id = (SELECT track_id FROM subsongs WHERE id = ?)", (ids[order[3]],))
    db.commit()
    assert play(at_third + ",FN1,RIGHT,DOWN,A", p.music) == order[4]
    assert len(queue()) == 4, "a hidden file is not queued"
    # Removing the row above keeps the place.
    assert play(at_third + ",FN1,RIGHT,UP,HOLDY,DOWN,A", p.music) == order[4]
    assert [r[0] for r in queue()] == [ids[n] for n in order if n not in (order[1], order[3])]

    # Clear queue is the last entry of its menu, and asks first.
    assert play(at_third + ",FN1,Y,UP,A,A", p.music) == "" and not queue()
    print("ok")


if __name__ == "__main__":
    main()
