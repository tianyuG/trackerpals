"""What the file browser shows: folders first, then playable files, sorted.

Kept free of pygame so it can be tested on its own.
"""

from __future__ import annotations

import os
import re
from dataclasses import dataclass
from pathlib import Path

from ..engines import Registry
from ..library import Database

SORTS = ["az", "za", "recent", "least"]
SORT_LABELS = {"az": "A–Z", "za": "Z–A", "recent": "Recent", "least": "Least recent"}


@dataclass
class Item:
    kind: str  # "root", "dir", "file", "subsong"
    path: Path
    name: str
    label: str = ""  # format chip text
    subsong: int | None = None
    subsong_count: int = 1
    last_played: float | None = None
    rating: int | None = None
    duration: float | None = None
    expanded: bool = False

    @property
    def key(self) -> tuple[str, int | None]:
        """Identity for selection: whole file/folder, or one subsong."""
        return (str(self.path), self.subsong)


def natural_key(name: str):
    return [int(part) if part.isdigit() else part.casefold() for part in re.split(r"(\d+)", name)]


def list_roots(roots: list[Path], music_roots: list[Path]) -> list[Item]:
    items = []
    for root in roots:
        kind_name = root.name if root not in music_roots else root.name or str(root)
        items.append(Item("root", root, kind_name, label="USB" if root not in music_roots else ""))
    return items


def list_folder(folder: Path, registry: Registry, db: Database, sort: str) -> list[Item]:
    dirs: list[Item] = []
    files: list[Item] = []
    try:
        entries = list(os.scandir(folder))
    except OSError:
        return []
    stats = db.folder_stats(folder)
    for entry in entries:
        if entry.name.startswith("."):
            continue
        try:
            is_dir = entry.is_dir()
        except OSError:
            continue
        path = Path(entry.path)
        if is_dir:
            dirs.append(Item("dir", path, entry.name))
        elif registry.is_playable(path):
            last, rating, count = stats.get(entry.path, (None, None, 1))
            files.append(Item("file", path, registry.display_name(path), registry.label_for(path),
                              subsong_count=count or 1, last_played=last, rating=rating))

    reverse_names = sort == "za"
    dirs.sort(key=lambda i: natural_key(i.name), reverse=reverse_names)
    files.sort(key=lambda i: natural_key(i.name), reverse=reverse_names)
    if sort == "recent":
        # Most recently played first; never-played files after, A-Z.
        files.sort(key=lambda i: -(i.last_played or 0.0))
    elif sort == "least":
        # Never played first, then the longest ago.
        files.sort(key=lambda i: i.last_played or 0.0)
    return dirs + files


def subsong_items(file_item: Item, db: Database) -> list[Item]:
    rows = db.subsongs_for_path(file_item.path)
    return [
        Item("subsong", file_item.path, r.title or f"Subsong {r.subsong + 1}", file_item.label,
             subsong=r.subsong, last_played=r.last_played, rating=r.rating, duration=r.duration)
        for r in rows
    ]
