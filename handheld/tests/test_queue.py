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

    # The file manager's menu, Playlists, past the three star lists, Mix.
    mix = "Y,DOWN,A,DOWN,DOWN,DOWN,A,"
    for start in (0, 2):
        assert play(mix + "DOWN," * start + "A", p.music) == order[start]
        q = queue()
        assert [r[0] for r in q] == [ids[n] for n in order], "the whole playlist, in its order"
        assert len({r[1] for r in q}) == 1 and q[0][1] and q[0][2] == "playlist://Mix", "as one group"
    at_third = mix + "DOWN,DOWN,A"
    assert play(at_third + ",R1", p.music) == order[3]
    assert play(at_third + ",L1", p.music) == order[1]

    # Expanding what is playing goes to the tune, so the next row is the next tune.
    assert play(at_third + ",FN1,RIGHT,DOWN,A", p.music) == order[3]
    assert play(at_third + ",FN1,RIGHT,UP,A", p.music) == order[1]
    assert play(at_third + ",FN1,RIGHT,LEFT,RIGHT,DOWN,A", p.music) == order[3], "again after collapsing"

    # A hidden tune has no row, but stays in the queue for when it is unhidden.
    db.execute("UPDATE tracks SET hidden = 1 WHERE id = (SELECT track_id FROM subsongs WHERE id = ?)", (ids[order[3]],))
    db.commit()
    assert play(at_third + ",FN1,RIGHT,DOWN,A", p.music) == order[4]
    assert len(queue()) == 5
    # Removing the row above keeps the place.
    assert play(at_third + ",FN1,RIGHT,UP,X,DOWN,A", p.music) == order[4]
    assert [r[0] for r in queue()] == [ids[n] for n in order if n != order[1]]

    assert play(at_third + ",FN1,HOLDX", p.music) == "" and not queue()
    print("ok")


if __name__ == "__main__":
    main()
