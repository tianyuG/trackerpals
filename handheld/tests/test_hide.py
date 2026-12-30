"""Drives the player with scripted buttons: hidden files are skipped.
Run: python3 handheld/tests/test_hide.py (TP_BIN picks another build)."""
from test_search import Player


def main() -> None:
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"
    files = sorted(f.name for f in amiga.iterdir())
    first, second, third = files[:3]

    def hidden() -> list:
        rows = p.db.execute("SELECT l.path FROM locations l JOIN tracks t ON t.id = l.track_id WHERE t.hidden ORDER BY 1")
        return [r[0].rsplit("/", 1)[1] for r in rows]

    # File manager menu on a file: Info, Hide.
    hide = "Y,DOWN,A"
    p.play(f"DOWN,{hide}", amiga)
    assert hidden() == [second]

    assert p.play("A", amiga) == first
    assert p.play("R1", amiga, keep_queue=True) == first, "R1 pages the file manager, it doesn't skip"
    assert p.play("A,R1", amiga) == third, "next passes over it"
    assert p.play("A,R1,L1", amiga) == first, "and so does previous"
    assert p.db.execute("SELECT COUNT(*) FROM queue").fetchone()[0] == len(files), "it stays in the queue"

    # A on a hidden file asks: Unhide and play, Unhide, Cancel.
    assert p.play("DOWN,A", amiga) == "" and hidden() == [second]
    assert p.play("DOWN,A,DOWN,DOWN,A", amiga) == "" and hidden() == [second]
    assert p.play("DOWN,A,DOWN,A", amiga) == "" and hidden() == []
    p.play(f"DOWN,{hide}", amiga)
    assert p.play("DOWN,A,A", amiga) == second and hidden() == []

    # The same menu entry takes it back.
    p.play(f"DOWN,{hide}", amiga)
    p.play(f"DOWN,{hide}", amiga)
    assert hidden() == []

    # Hidden from Now Playing (the entry after Clear rating): the next tune starts.
    assert p.play("A,Y,DOWN,DOWN,DOWN,DOWN,DOWN,A", amiga) == second
    assert hidden() == [first]

    # A playlist and random play pass over it too.
    p.db.execute("UPDATE subsongs SET rating = 5 WHERE track_id IN "
                 "(SELECT track_id FROM locations WHERE path IN (?, ?))", (str(amiga / first), str(amiga / second)))
    p.db.execute("UPDATE tracks SET hidden = 1 WHERE id IN (SELECT track_id FROM locations WHERE path NOT LIKE ?)",
                 (f"%{second}",))
    p.db.commit()
    assert p.play("Y,DOWN,DOWN,DOWN,DOWN,DOWN,DOWN,A,A,A", amiga) == second, "5 stars, from the hidden one"
    p.db.execute("DELETE FROM plays")
    p.db.execute("DELETE FROM shuffle_played")
    p.play("Y,DOWN,DOWN,DOWN,DOWN,A", amiga)
    marked = {r[0].rsplit("/", 1)[1] for r in p.db.execute("SELECT path FROM shuffle_played")}
    assert marked == {second}, marked
    print("ok")


if __name__ == "__main__":
    main()
