"""Drives the player with scripted buttons: search, star playlists, locate, rating.
Run: python3 handheld/tests/test_search.py (TP_BIN picks another build)."""
import sqlite3
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import screenshots as shots  # noqa: E402

# On the keyboard, starting from Q: "gl" (tiles of a word none of the others share).
TYPE_GL = "RDOWN,RRIGHT,RRIGHT,RRIGHT,RRIGHT,RPRESS,RIGHT,RIGHT,RIGHT,RIGHT,A"
PLAYING = """SELECT l.path FROM queue q JOIN subsongs s ON s.id = q.subsong_id JOIN locations l ON l.track_id = s.track_id
             WHERE q.position = (SELECT value FROM settings WHERE key = 'queue_position')"""


class Player:
    def __init__(self) -> None:
        tmp = Path(tempfile.mkdtemp())
        self.music, self.data = tmp / "Music", tmp / "data"
        shots.OUT = tmp
        shots.build_library(self.music)
        shots.run(self.data, self.music, None)
        self.db = sqlite3.connect(self.data / "trackerpals.db")

    def playing(self) -> str:
        row = self.db.execute(PLAYING).fetchone()
        return Path(row[0]).name if row else ""

    def play(self, keys: str, folder: Path, keep_queue: bool = False) -> str:
        """Starts in `folder` with its first row highlighted, presses the
        buttons and returns the file that was playing at the end."""
        values = [("last_folder", str(folder)), ("last_sel", "0")]
        if not keep_queue:
            self.db.execute("DELETE FROM queue")
            values.append(("queue_position", "-1"))
        for item in values:
            self.db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES (?, ?)", item)
        self.db.commit()
        shots.run(self.data, self.music, "shot", keys, 20)
        return self.playing()


def main() -> None:
    player = Player()
    db, music, play = player.db, player.music, player.play
    amiga = music / "Amiga" / "Demoscene"
    assert play(f"FN2,{TYPE_GL},LPRESS", amiga) == "glass_rain.mod"
    assert play(f"FN2,{TYPE_GL},LPRESS", music) == "", "only this folder"
    assert play(f"FN2,Y,{TYPE_GL},LPRESS", music) == "glass_rain.mod", "with subfolders"
    assert play(f"FN2,Y,X,{TYPE_GL},LPRESS", music) == "", "no such artist"
    assert play(f"FN2,X,X,{TYPE_GL},LPRESS", amiga) == "glass_rain.mod", "file name"

    # Cancelling an add menu leaves the highlight on the same result.
    type_a = "Y,RDOWN,RPRESS"  # "a", whole library
    third = play(f"FN2,{type_a},LDOWN,LDOWN,LPRESS", music)
    assert third, "a third result"
    for menu in ("LLEFT,B", "LRIGHT,B", "LLEFT,LRIGHT", "HOLDX,B"):
        assert play(f"FN2,{type_a},LDOWN,LDOWN,{menu},LPRESS", music) == third, menu

    # Y menu: the first entry finds the tune that is playing.
    play(f"FN2,Y,{TYPE_GL},LPRESS,SELECT,Y,A", music)
    assert db.execute("SELECT value FROM settings WHERE key = 'last_folder'").fetchone()[0] == str(amiga)

    db.execute("UPDATE subsongs SET rating = 4 WHERE track_id = (SELECT track_id FROM locations WHERE path = ?)",
               (str(amiga / "first_light.mod"),))
    db.commit()
    stars = "Y,DOWN,A"  # Random play, Playlists
    assert play(stars + ",A,A", music) == "", "5 stars"
    assert play(stars + ",DOWN,A,A", music) == "first_light.mod", "4 stars"
    assert play(stars + ",DOWN,DOWN,A,A", music) == "first_light.mod", "5 + 4 stars"

    def rate(keys: str) -> int:
        play("A," + keys, amiga)
        return db.execute("SELECT s.rating FROM subsongs s JOIN locations l ON l.track_id = s.track_id WHERE l.path = ?",
                          (str(amiga / "aurora_over_the_harbour.mod"),)).fetchone()[0] or 0

    # FN1 opens the queue at the tune that is playing, and closes it again.
    tunes = sorted(f.name for f in amiga.iterdir())
    assert play("A,FN1,RIGHT,DOWN,A", amiga) == tunes[1]
    assert play("A,SELECT,FN1,FN1,DOWN,DOWN,A", amiga) == tunes[2], "back in the file manager"

    # X, pressed or held, closes the info screens that it opens.
    for keys in ("A,X,X,R1", "A,X,HOLDX,R1", "A,HOLDX,X,R1", "A,HOLDX,HOLDX,R1"):
        assert play(keys, amiga) == tunes[1], keys
    assert play("DOWN,HOLDX,X,A", amiga) == tunes[1], "back in the file manager"

    # Sorting by type: the types A-Z, by name within each. Playing follows the order.
    mixed = music / "Mixed"
    mixed.mkdir()
    for source, name in ((amiga / tunes[0], "b.mod"), (amiga / tunes[1], "d.mod"), (music / "AHX" / "karma.ahx", "a.ahx"),
                         (music / "C64" / "rasterline.sid", "c.sid"), (music / "C64" / "rasterline.sid", "a2.sid")):
        (mixed / name).write_bytes(source.read_bytes() + name.encode())  # not a copy of a known tune
    orders = {0: "a.ahx a2.sid b.mod c.sid d.mod", 1: "d.mod c.sid b.mod a2.sid a.ahx",
              4: "a.ahx b.mod d.mod a2.sid c.sid", 5: "a.ahx d.mod b.mod c.sid a2.sid"}
    for number, order in orders.items():
        db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('sort', ?)", (number,))
        got = play("A,R1,R1", mixed)
        assert got == order.split()[2], (number, order, got)
        paths = [Path(r[0]).name for r in db.execute(
            "SELECT (SELECT path FROM locations l JOIN subsongs s ON s.track_id = l.track_id WHERE s.id = q.subsong_id "
            "AND l.path LIKE '%/Mixed/%') FROM queue q ORDER BY q.position")]
        assert paths == order.split(), (number, paths)
    for number, after in ((0, 1), (1, 4), (4, 5), (5, 2), (2, 3), (3, 0)):  # the order R2 goes through
        db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES ('sort', ?)", (number,))
        play("R2", mixed)
        assert db.execute("SELECT value FROM settings WHERE key = 'sort'").fetchone()[0] == str(after), number
    db.execute("DELETE FROM settings WHERE key = 'sort'")
    db.commit()

    # The stars wrap around: none, down to 5, up to none, up to 1.
    assert [rate("DOWN"), rate("DOWN"), rate("UP"), rate("UP"), rate("UP")] == [5, 4, 5, 0, 1]
    print("ok")


if __name__ == "__main__":
    main()
