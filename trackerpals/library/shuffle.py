"""Random play over a folder tree: no repeats until every entry has played once.

Each subsong counts as its own entry. Progress is stored in the database, so a
reboot in the middle of a long shuffle picks up where it left off.
"""

from __future__ import annotations

import os
import random
from pathlib import Path

from ..engines import Registry
from .db import Database

Entry = tuple[str, int]  # (path, subsong index)


def collect_entries(folder: Path, registry: Registry, db: Database) -> list[Entry]:
    """Every playable (file, subsong) under a folder. Unindexed files count once."""
    entries: list[Entry] = []
    for dirpath, dirnames, filenames in os.walk(folder):
        dirnames[:] = [d for d in dirnames if not d.startswith(".")]
        stats = db.folder_stats(Path(dirpath))
        for name in filenames:
            if name.startswith("."):
                continue
            path = os.path.join(dirpath, name)
            if not registry.is_playable(path):
                continue
            count = stats.get(path, (None, None, 1))[2] or 1
            entries.extend((path, i) for i in range(count))
    return entries


class Shuffler:
    def __init__(self, db: Database, folder: Path, entries: list[Entry], rng: random.Random | None = None):
        self.db = db
        self.scope = str(folder)
        self.folder = Path(folder)
        self.entries = entries
        self.rng = rng or random.Random()
        self.last: Entry | None = None

    def next(self) -> Entry | None:
        if not self.entries:
            return None
        played = self.db.shuffle_played(self.scope)
        pool = [e for e in self.entries if e not in played]
        if not pool:
            # Everything has played: start a new round, but never with the track just heard.
            self.db.shuffle_reset(self.scope)
            pool = [e for e in self.entries if e != self.last] or list(self.entries)
        choice = self.rng.choice(pool)
        self.db.shuffle_mark(self.scope, *choice)
        self.last = choice
        return choice
