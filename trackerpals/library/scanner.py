"""Walks the library folders and keeps the database in step with the files."""

from __future__ import annotations

import hashlib
import logging
import os
import threading
import time
from pathlib import Path
from typing import Callable

from ..engines import EngineError, Registry
from .db import Database

log = logging.getLogger(__name__)


def content_hash(path: Path) -> str:
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class Scanner:
    def __init__(self, db: Database, registry: Registry):
        self.db = db
        self.registry = registry

    def index_file(self, path: Path, root: Path | None = None) -> int | None:
        """Make sure a file is in the database. Returns its track id, or None if unplayable."""
        path = Path(path)
        try:
            st = path.stat()
        except OSError:
            return None
        known = self.db.location(path)
        if known and known["size"] == st.st_size and known["mtime"] == st.st_mtime:
            self.db.touch_location(path)
            return known["track_id"]
        if not self.registry.is_playable(path):
            return None
        try:
            probe = self.registry.probe(path)
        except (EngineError, OSError) as exc:
            log.info("skipping %s: %s", path, exc)
            return None
        return self.db.upsert_file(path, root, st.st_size, st.st_mtime, content_hash(path), probe)

    def scan(self, root: Path, stop: threading.Event | None = None,
             progress: Callable[[int], None] | None = None) -> int:
        """Index everything under root and forget files that are gone. Returns files indexed."""
        root = Path(root)
        if not root.is_dir():
            return 0
        seen: set[str] = set()
        count = 0
        for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
            dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
            for name in sorted(filenames):
                if stop is not None and stop.is_set():
                    return count
                if name.startswith("."):
                    continue
                path = Path(dirpath) / name
                if not self.registry.is_playable(path):
                    continue
                if self.index_file(path, root) is not None:
                    seen.add(str(path))
                    count += 1
                    if progress and count % 50 == 0:
                        progress(count)
        for stale in set(self.db.locations_under(root)) - seen:
            self.db.remove_location(Path(stale))
        return count


class BackgroundScanner:
    """Rescans every root when the set of roots changes (a USB drive appears), or on request."""

    def __init__(self, scanner: Scanner, roots: Callable[[], list[Path]], interval: float = 5.0):
        self.scanner = scanner
        self.roots = roots
        self.interval = interval
        self.status = ""
        self._stop = threading.Event()
        self._wake = threading.Event()
        self._thread = threading.Thread(target=self._run, name="scanner", daemon=True)
        self._scanned: set[Path] = set()

    def start(self):
        self._thread.start()

    def request_rescan(self):
        self._scanned.clear()
        self._wake.set()

    def stop(self):
        self._stop.set()
        self._wake.set()

    def _run(self):
        while not self._stop.is_set():
            current = set(self.roots())
            for root in sorted(current - self._scanned):
                self.status = f"Scanning {root.name}"
                try:
                    n = self.scanner.scan(root, self._stop,
                                          lambda c, r=root: setattr(self, "status", f"Scanning {r.name}: {c}"))
                    log.info("scanned %s: %d files", root, n)
                except Exception:  # keep the thread alive whatever a file does
                    log.exception("scan of %s failed", root)
                self._scanned.add(root)
            self._scanned &= current
            self.status = ""
            self._wake.wait(self.interval)
            self._wake.clear()
            time.sleep(0)
