"""Drives the player with scripted buttons: search, star playlists, locate.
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


def main() -> None:
    tmp = Path(tempfile.mkdtemp())
    music, data = tmp / "Music", tmp / "data"
    shots.OUT = tmp
    shots.build_library(music)
    shots.run(data, music, None)
    db = sqlite3.connect(data / "trackerpals.db")

    def play(keys: str, folder: Path) -> str:
        db.execute("DELETE FROM queue")
        for k, v in (("last_folder", str(folder)), ("last_sel", "0"), ("queue_position", "-1")):
            db.execute("INSERT OR REPLACE INTO settings(key, value) VALUES (?, ?)", (k, v))
        db.commit()
        shots.run(data, music, "shot", keys, 20)
        row = db.execute(PLAYING).fetchone()
        return Path(row[0]).name if row else ""

    amiga = music / "Amiga" / "Demoscene"
    assert play(f"FN2,{TYPE_GL},LPRESS", amiga) == "glass_rain.mod"
    assert play(f"FN2,{TYPE_GL},LPRESS", music) == "", "only this folder"
    assert play(f"FN2,Y,{TYPE_GL},LPRESS", music) == "glass_rain.mod", "with subfolders"
    assert play(f"FN2,Y,X,{TYPE_GL},LPRESS", music) == "", "no such artist"
    assert play(f"FN2,X,X,{TYPE_GL},LPRESS", amiga) == "glass_rain.mod", "file name"

    # Y menu: the first entry finds the tune that is playing.
    play(f"FN2,Y,{TYPE_GL},LPRESS,SELECT,Y,A", music)
    assert db.execute("SELECT value FROM settings WHERE key = 'last_folder'").fetchone()[0] == str(amiga)

    db.execute("UPDATE subsongs SET rating = 4 WHERE track_id = (SELECT track_id FROM locations WHERE path = ?)",
               (str(amiga / "first_light.mod"),))
    db.commit()
    stars = "Y,DOWN,DOWN,DOWN,DOWN,A"  # Search, Show, Random play, Queue, Playlists
    assert play(stars + ",A,A", music) == "", "5 stars"
    assert play(stars + ",DOWN,A,A", music) == "first_light.mod", "4 stars"
    assert play(stars + ",DOWN,DOWN,A,A", music) == "first_light.mod", "5 + 4 stars"
    print("ok")


if __name__ == "__main__":
    main()
