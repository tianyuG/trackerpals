"""SQLite storage: tracks, where they live, subsongs with ratings, play history,
playlists, the queue and shuffle progress.

Ratings and history belong to a subsong of a track, and a track is identified
by its content hash, so they survive renaming, moving or re-plugging a drive.
"""

from __future__ import annotations

import os
import sqlite3
import threading
import time
from dataclasses import dataclass
from pathlib import Path

from ..engines import ProbeResult

SCHEMA = """
CREATE TABLE IF NOT EXISTS roots (
    id INTEGER PRIMARY KEY,
    path TEXT NOT NULL UNIQUE,
    label TEXT
);
CREATE TABLE IF NOT EXISTS tracks (
    id INTEGER PRIMARY KEY,
    content_hash TEXT NOT NULL UNIQUE,
    format TEXT,
    title TEXT,
    author TEXT,
    channels INTEGER,
    subsong_count INTEGER NOT NULL DEFAULT 1,
    default_subsong INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE IF NOT EXISTS locations (
    id INTEGER PRIMARY KEY,
    track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
    root_id INTEGER REFERENCES roots(id),
    path TEXT NOT NULL UNIQUE,
    dir TEXT NOT NULL,
    size INTEGER,
    mtime REAL,
    last_seen REAL
);
CREATE INDEX IF NOT EXISTS locations_dir ON locations(dir);
CREATE INDEX IF NOT EXISTS locations_track ON locations(track_id);
CREATE TABLE IF NOT EXISTS subsongs (
    id INTEGER PRIMARY KEY,
    track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
    subsong INTEGER NOT NULL,
    title TEXT,
    duration_ms INTEGER,
    rating INTEGER CHECK (rating IS NULL OR rating BETWEEN 1 AND 5),
    UNIQUE (track_id, subsong)
);
CREATE TABLE IF NOT EXISTS plays (
    id INTEGER PRIMARY KEY,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE,
    played_at REAL NOT NULL
);
CREATE INDEX IF NOT EXISTS plays_subsong ON plays(subsong_id, played_at);
CREATE TRIGGER IF NOT EXISTS plays_keep_last_10 AFTER INSERT ON plays BEGIN
    DELETE FROM plays WHERE subsong_id = NEW.subsong_id AND id NOT IN (
        SELECT id FROM plays WHERE subsong_id = NEW.subsong_id
        ORDER BY played_at DESC, id DESC LIMIT 10);
END;
CREATE TABLE IF NOT EXISTS playlists (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    created_at REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS playlist_items (
    id INTEGER PRIMARY KEY,
    playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE,
    position INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS queue (
    position INTEGER PRIMARY KEY,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS shuffle_played (
    scope TEXT NOT NULL,
    path TEXT NOT NULL,
    subsong INTEGER NOT NULL,
    PRIMARY KEY (scope, path, subsong)
);
CREATE TABLE IF NOT EXISTS settings (
    key TEXT PRIMARY KEY,
    value TEXT
);
"""


@dataclass
class SubsongRow:
    id: int
    track_id: int
    subsong: int
    title: str
    duration: float | None
    rating: int | None
    last_played: float | None


@dataclass
class PlaylistRow:
    id: int
    name: str
    count: int


class Database:
    """One connection per thread, all on the same file."""

    def __init__(self, path: Path | str):
        self.path = str(path)
        if self.path != ":memory:":
            Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        self._local = threading.local()
        self._write_lock = threading.RLock()
        with self.conn:
            self.conn.executescript(SCHEMA)

    @property
    def conn(self) -> sqlite3.Connection:
        conn = getattr(self._local, "conn", None)
        if conn is None:
            conn = sqlite3.connect(self.path, timeout=30)
            conn.row_factory = sqlite3.Row
            conn.execute("PRAGMA foreign_keys = ON")
            if self.path != ":memory:":
                conn.execute("PRAGMA journal_mode = WAL")
                conn.execute("PRAGMA synchronous = NORMAL")
            self._local.conn = conn
        return conn

    def _write(self, sql: str, args=()) -> sqlite3.Cursor:
        with self._write_lock, self.conn:
            return self.conn.execute(sql, args)

    # ---- library -----------------------------------------------------

    def root_id(self, root: Path) -> int:
        root_s = str(root)
        row = self.conn.execute("SELECT id FROM roots WHERE path = ?", (root_s,)).fetchone()
        if row:
            return row["id"]
        return self._write("INSERT INTO roots(path, label) VALUES (?, ?)", (root_s, root.name)).lastrowid

    def location(self, path: Path) -> sqlite3.Row | None:
        return self.conn.execute(
            "SELECT track_id, size, mtime FROM locations WHERE path = ?", (str(path),)
        ).fetchone()

    def touch_location(self, path: Path) -> None:
        self._write("UPDATE locations SET last_seen = ? WHERE path = ?", (time.time(), str(path)))

    def upsert_file(self, path: Path, root: Path | None, size: int, mtime: float,
                    content_hash: str, probe: ProbeResult) -> int:
        """Record a file and its subsongs. Returns the track id."""
        with self._write_lock, self.conn as c:
            row = c.execute("SELECT id FROM tracks WHERE content_hash = ?", (content_hash,)).fetchone()
            count = max(1, len(probe.subsongs))
            if row:
                track_id = row["id"]
                c.execute(
                    "UPDATE tracks SET format=?, title=?, author=?, channels=?, subsong_count=?, "
                    "default_subsong=? WHERE id=?",
                    (probe.format, probe.title, probe.author, probe.channels, count,
                     probe.default_subsong, track_id),
                )
            else:
                track_id = c.execute(
                    "INSERT INTO tracks(content_hash, format, title, author, channels, subsong_count, "
                    "default_subsong) VALUES (?,?,?,?,?,?,?)",
                    (content_hash, probe.format, probe.title, probe.author, probe.channels, count,
                     probe.default_subsong),
                ).lastrowid
            for sub in probe.subsongs or []:
                duration_ms = int(sub.duration * 1000) if sub.duration else None
                c.execute(
                    "INSERT INTO subsongs(track_id, subsong, title, duration_ms) VALUES (?,?,?,?) "
                    "ON CONFLICT(track_id, subsong) DO UPDATE SET title=excluded.title, "
                    "duration_ms=excluded.duration_ms",
                    (track_id, sub.index, sub.title, duration_ms),
                )
            if not probe.subsongs:
                c.execute("INSERT OR IGNORE INTO subsongs(track_id, subsong) VALUES (?, 0)", (track_id,))
            root_id = None
            if root is not None:
                r = c.execute("SELECT id FROM roots WHERE path = ?", (str(root),)).fetchone()
                root_id = r["id"] if r else c.execute(
                    "INSERT INTO roots(path, label) VALUES (?, ?)", (str(root), root.name)).lastrowid
            c.execute(
                "INSERT INTO locations(track_id, root_id, path, dir, size, mtime, last_seen) "
                "VALUES (?,?,?,?,?,?,?) ON CONFLICT(path) DO UPDATE SET track_id=excluded.track_id, "
                "root_id=excluded.root_id, size=excluded.size, mtime=excluded.mtime, "
                "last_seen=excluded.last_seen",
                (track_id, root_id, str(path), str(path.parent), size, mtime, time.time()),
            )
        return track_id

    def remove_location(self, path: Path) -> None:
        self._write("DELETE FROM locations WHERE path = ?", (str(path),))

    def locations_under(self, folder: Path) -> list[str]:
        folder_s = str(folder).rstrip("/")
        rows = self.conn.execute(
            "SELECT path FROM locations WHERE dir = ? OR dir LIKE ? ESCAPE '\\'",
            (folder_s, _like_prefix(folder_s + "/")),
        ).fetchall()
        return [r["path"] for r in rows]

    def _subsong_rows(self, where: str, args) -> list[SubsongRow]:
        rows = self.conn.execute(
            "SELECT s.id, s.track_id, s.subsong, s.title, s.duration_ms, s.rating, "
            "(SELECT MAX(played_at) FROM plays p WHERE p.subsong_id = s.id) AS last_played "
            f"FROM subsongs s {where} ORDER BY s.subsong", args,
        ).fetchall()
        return [SubsongRow(r["id"], r["track_id"], r["subsong"], r["title"] or "",
                           r["duration_ms"] / 1000 if r["duration_ms"] else None,
                           r["rating"], r["last_played"]) for r in rows]

    def subsongs_for_path(self, path: Path) -> list[SubsongRow]:
        return self._subsong_rows(
            "JOIN locations l ON l.track_id = s.track_id WHERE l.path = ?", (str(path),))

    def subsong(self, subsong_id: int) -> SubsongRow | None:
        rows = self._subsong_rows("WHERE s.id = ?", (subsong_id,))
        return rows[0] if rows else None

    def subsong_id(self, path: Path, subsong: int) -> int | None:
        row = self.conn.execute(
            "SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id "
            "WHERE l.path = ? AND s.subsong = ?", (str(path), subsong),
        ).fetchone()
        return row["id"] if row else None

    def track_info(self, track_id: int) -> sqlite3.Row | None:
        return self.conn.execute("SELECT * FROM tracks WHERE id = ?", (track_id,)).fetchone()

    def resolve(self, subsong_id: int) -> tuple[Path, int] | None:
        """Where a subsong can be played from right now: (path, subsong index)."""
        rows = self.conn.execute(
            "SELECT l.path, s.subsong FROM subsongs s JOIN locations l ON l.track_id = s.track_id "
            "WHERE s.id = ? ORDER BY l.last_seen DESC", (subsong_id,),
        ).fetchall()
        for r in rows:
            if os.path.exists(r["path"]):
                return Path(r["path"]), r["subsong"]
        return None

    def describe(self, subsong_id: int) -> dict | None:
        """Display details for a subsong: title, format, rating, and a playable path if any."""
        row = self.conn.execute(
            "SELECT s.subsong, s.title AS sub_title, s.rating, s.duration_ms, t.title, t.format, "
            "t.subsong_count FROM subsongs s JOIN tracks t ON t.id = s.track_id WHERE s.id = ?",
            (subsong_id,),
        ).fetchone()
        if row is None:
            return None
        where = self.resolve(subsong_id)
        any_path = where[0] if where else None
        if any_path is None:
            loc = self.conn.execute(
                "SELECT l.path FROM locations l JOIN subsongs s ON s.track_id = l.track_id "
                "WHERE s.id = ? LIMIT 1", (subsong_id,)).fetchone()
            name = Path(loc["path"]).name if loc else "(missing)"
        else:
            name = any_path.name
        title = row["title"] or (name.rsplit(".", 1)[0] if any_path or name != "(missing)" else name)
        if row["subsong_count"] > 1:
            title += f" #{row['subsong'] + 1}"
            if row["sub_title"]:
                title += f" {row['sub_title']}"
        return {
            "title": title, "file": name, "format": row["format"] or "", "rating": row["rating"],
            "path": any_path, "subsong": row["subsong"],
            "duration": row["duration_ms"] / 1000 if row["duration_ms"] else None,
        }

    def folder_stats(self, folder: Path) -> dict[str, tuple[float | None, int | None, int]]:
        """For files directly in a folder: path -> (last played, best rating, subsong count)."""
        rows = self.conn.execute(
            "SELECT l.path, MAX(p.played_at) AS last_played, MAX(s.rating) AS rating, "
            "t.subsong_count AS count FROM locations l "
            "JOIN tracks t ON t.id = l.track_id "
            "JOIN subsongs s ON s.track_id = l.track_id "
            "LEFT JOIN plays p ON p.subsong_id = s.id "
            "WHERE l.dir = ? GROUP BY l.path", (str(folder),),
        ).fetchall()
        return {r["path"]: (r["last_played"], r["rating"], r["count"]) for r in rows}

    # ---- ratings and history ----------------------------------------

    def set_rating(self, subsong_id: int, rating: int | None) -> None:
        if rating is not None and not 1 <= rating <= 5:
            raise ValueError("rating must be 1-5 or None")
        self._write("UPDATE subsongs SET rating = ? WHERE id = ?", (rating, subsong_id))

    def record_play(self, subsong_id: int, at: float | None = None) -> None:
        self._write("INSERT INTO plays(subsong_id, played_at) VALUES (?, ?)",
                    (subsong_id, at if at is not None else time.time()))

    def last_plays(self, subsong_id: int) -> list[float]:
        rows = self.conn.execute(
            "SELECT played_at FROM plays WHERE subsong_id = ? ORDER BY played_at DESC, id DESC",
            (subsong_id,),
        ).fetchall()
        return [r["played_at"] for r in rows]

    # ---- playlists ---------------------------------------------------

    def create_playlist(self, name: str) -> int:
        return self._write("INSERT INTO playlists(name, created_at) VALUES (?, ?)",
                           (name, time.time())).lastrowid

    def next_playlist_name(self) -> str:
        names = {r["name"] for r in self.conn.execute("SELECT name FROM playlists")}
        n = 1
        while f"Playlist {n}" in names:
            n += 1
        return f"Playlist {n}"

    def playlists(self) -> list[PlaylistRow]:
        rows = self.conn.execute(
            "SELECT p.id, p.name, COUNT(i.id) AS n FROM playlists p "
            "LEFT JOIN playlist_items i ON i.playlist_id = p.id GROUP BY p.id ORDER BY p.name",
        ).fetchall()
        return [PlaylistRow(r["id"], r["name"], r["n"]) for r in rows]

    def playlist_items(self, playlist_id: int) -> list[int]:
        rows = self.conn.execute(
            "SELECT subsong_id FROM playlist_items WHERE playlist_id = ? ORDER BY position, id",
            (playlist_id,),
        ).fetchall()
        return [r["subsong_id"] for r in rows]

    def add_to_playlist(self, playlist_id: int, subsong_ids: list[int]) -> None:
        with self._write_lock, self.conn as c:
            start = c.execute("SELECT COALESCE(MAX(position), -1) + 1 FROM playlist_items "
                              "WHERE playlist_id = ?", (playlist_id,)).fetchone()[0]
            c.executemany(
                "INSERT INTO playlist_items(playlist_id, subsong_id, position) VALUES (?,?,?)",
                [(playlist_id, sid, start + i) for i, sid in enumerate(subsong_ids)],
            )

    def delete_playlist(self, playlist_id: int) -> None:
        self._write("DELETE FROM playlists WHERE id = ?", (playlist_id,))

    # ---- queue -------------------------------------------------------

    def queue(self) -> list[int]:
        return [r["subsong_id"] for r in
                self.conn.execute("SELECT subsong_id FROM queue ORDER BY position")]

    def set_queue(self, subsong_ids: list[int]) -> None:
        with self._write_lock, self.conn as c:
            c.execute("DELETE FROM queue")
            c.executemany("INSERT INTO queue(position, subsong_id) VALUES (?, ?)",
                          list(enumerate(subsong_ids)))

    def queue_position(self) -> int:
        value = self.get_setting("queue_position")
        return int(value) if value is not None else -1

    def set_queue_position(self, index: int) -> None:
        self.set_setting("queue_position", str(index))

    # ---- shuffle -----------------------------------------------------

    def shuffle_played(self, scope: str) -> set[tuple[str, int]]:
        rows = self.conn.execute("SELECT path, subsong FROM shuffle_played WHERE scope = ?", (scope,))
        return {(r["path"], r["subsong"]) for r in rows}

    def shuffle_mark(self, scope: str, path: str, subsong: int) -> None:
        self._write("INSERT OR IGNORE INTO shuffle_played(scope, path, subsong) VALUES (?,?,?)",
                    (scope, path, subsong))

    def shuffle_reset(self, scope: str) -> None:
        self._write("DELETE FROM shuffle_played WHERE scope = ?", (scope,))

    # ---- settings ----------------------------------------------------

    def get_setting(self, key: str, default: str | None = None) -> str | None:
        row = self.conn.execute("SELECT value FROM settings WHERE key = ?", (key,)).fetchone()
        return row["value"] if row else default

    def set_setting(self, key: str, value: str | None) -> None:
        self._write("INSERT INTO settings(key, value) VALUES (?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET value = excluded.value", (key, value))


def _like_prefix(prefix: str) -> str:
    escaped = prefix.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_")
    return escaped + "%"
