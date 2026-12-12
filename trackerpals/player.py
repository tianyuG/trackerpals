"""Playback control: the queue, random play, play counting, and the visual
snapshots the Now Playing screen draws.

The audio device thread calls ``_fill``; everything else is called from the UI
thread. A lock keeps them from touching the current song at the same time.
"""

from __future__ import annotations

import logging
import threading
import time
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from .audio import NullOutput, SoundDeviceOutput
from .engines import EngineError, PatternWindow, Registry, Song
from .library import Database, Scanner, Shuffler, collect_entries

log = logging.getLogger(__name__)

PATTERN_ROWS_BEFORE = 12
PATTERN_ROWS_AFTER = 12


@dataclass
class Snapshot:
    audible_at: float
    position: float = 0.0
    levels: list[float] = field(default_factory=list)
    master: float = 0.0
    pattern: PatternWindow | None = None
    notes: list[str] | None = None
    wave: np.ndarray | None = None  # mono mix, -1..1, for the master oscilloscope


@dataclass
class NowPlaying:
    path: Path
    subsong: int
    subsong_id: int | None
    song: Song


def _downsample(block: np.ndarray, points: int = 256) -> np.ndarray | None:
    if len(block) == 0:
        return None
    mono = block.mean(axis=1) / 32768.0
    idx = np.linspace(0, len(mono) - 1, points).astype(int)
    return mono[idx]


class Player:
    def __init__(self, registry: Registry, db: Database, scanner: Scanner, sample_rate: int = 48000,
                 play_count_seconds: float = 30.0, visual_delay: float = 0.0,
                 output_cls=SoundDeviceOutput, device: str | None = None):
        self.registry = registry
        self.db = db
        self.scanner = scanner
        self.sample_rate = sample_rate
        self.play_count_seconds = play_count_seconds
        self.visual_delay = visual_delay
        self.current: NowPlaying | None = None
        self.paused = False
        self.shuffler: Shuffler | None = None
        self.error: str | None = None
        self._lock = threading.RLock()
        self._ended = False
        self._counted = False
        self._snapshots: deque[Snapshot] = deque(maxlen=128)
        try:
            self.output = output_cls(sample_rate, self._fill, device=device)
        except Exception as exc:  # no sound device: keep the UI usable
            log.error("audio output unavailable (%s); running silent", exc)
            self.error = f"No audio output: {exc}"
            self.output = NullOutput(sample_rate, self._fill)
        self.output.start()

    # ---- audio thread ------------------------------------------------

    def _fill(self, frames: int) -> np.ndarray:
        out = np.zeros((frames, 2), dtype=np.int16)
        with self._lock:
            now = self.current
            if now is None or self.paused or self._ended:
                return out
            try:
                block = now.song.render(frames)
            except Exception:
                log.exception("render failed")
                block = np.zeros((0, 2), dtype=np.int16)
            out[: len(block)] = block
            if len(block) < frames:
                self._ended = True
            snap = Snapshot(
                audible_at=time.monotonic() + self.output.latency + self.visual_delay,
                position=now.song.position(),
                levels=now.song.channel_levels(),
                master=float(np.abs(block).max()) / 32768.0 if len(block) else 0.0,
                pattern=now.song.pattern_window(PATTERN_ROWS_BEFORE, PATTERN_ROWS_AFTER),
                notes=now.song.channel_notes(),
                wave=_downsample(block),
            )
            self._snapshots.append(snap)
        return out

    # ---- what the UI reads ------------------------------------------

    def snapshot(self) -> Snapshot | None:
        """The newest snapshot that should be audible by now."""
        now = time.monotonic()
        best = None
        for snap in self._snapshots:
            if snap.audible_at <= now:
                best = snap
            else:
                break
        if best is None and self._snapshots:
            best = self._snapshots[0]
        return best

    def position(self) -> float:
        snap = self.snapshot()
        if snap is not None:
            return snap.position
        return 0.0

    @property
    def playing(self) -> bool:
        return self.current is not None and not self.paused and not self._ended

    @property
    def mode(self) -> str:
        return "shuffle" if self.shuffler else "queue"

    # ---- starting playback ------------------------------------------

    def _subsong_id(self, path: Path, subsong: int) -> int | None:
        if self.scanner.index_file(path) is None:
            return None
        return self.db.subsong_id(path, subsong)

    def _start(self, path: Path, subsong: int | None) -> bool:
        try:
            song = self.registry.open(path, subsong)
        except (EngineError, OSError) as exc:
            log.warning("cannot play %s: %s", path, exc)
            self.error = str(exc)
            return False
        sub_id = self._subsong_id(path, song.subsong)
        with self._lock:
            if self.current is not None:
                self.current.song.close()
            self.current = NowPlaying(Path(path), song.subsong, sub_id, song)
            self._snapshots.clear()
            self._ended = False
            self._counted = False
            self.paused = False
            self.error = None
        return True

    def play_now(self, path: Path, subsong: int | None = None) -> bool:
        """Play a file straight away. It goes into the queue right after the current entry."""
        if subsong is None:
            rows = self.db.subsongs_for_path(path) if self.scanner.index_file(path) else []
            track = self.db.track_info(rows[0].track_id) if rows else None
            subsong = track["default_subsong"] if track else None
        if not self._start(Path(path), subsong):
            return False
        sub_id = self.current.subsong_id
        if sub_id is not None and not self.shuffler:
            queue = self.db.queue()
            pos = self.db.queue_position()
            insert_at = pos + 1 if 0 <= pos < len(queue) else len(queue)
            queue.insert(insert_at, sub_id)
            self.db.set_queue(queue)
            self.db.set_queue_position(insert_at)
        return True

    def play_queue_index(self, index: int) -> bool:
        queue = self.db.queue()
        while 0 <= index < len(queue):
            where = self.db.resolve(queue[index])
            self.db.set_queue_position(index)
            if where and self._start(*where):
                return True
            index += 1  # file missing (drive unplugged?): skip it
        return False

    def enqueue(self, subsong_ids: list[int], next_up: bool) -> None:
        queue = self.db.queue()
        pos = self.db.queue_position()
        if next_up:
            at = pos + 1 if 0 <= pos < len(queue) else len(queue)
            queue[at:at] = subsong_ids
        else:
            queue.extend(subsong_ids)
        self.db.set_queue(queue)
        if pos < 0 and queue:
            self.db.set_queue_position(-1)

    def enqueue_paths(self, items: list[tuple[Path, int | None]], next_up: bool) -> int:
        ids = self.ids_for(items)
        self.enqueue(ids, next_up)
        return len(ids)

    def ids_for(self, items: list[tuple[Path, int | None]]) -> list[int]:
        """Subsong ids for (path, subsong) pairs; subsong None means every subsong of the file."""
        ids: list[int] = []
        for path, subsong in items:
            if self.scanner.index_file(path) is None:
                continue
            rows = self.db.subsongs_for_path(path)
            if subsong is None:
                ids.extend(r.id for r in rows)
            else:
                ids.extend(r.id for r in rows if r.subsong == subsong)
        return ids

    def clear_queue(self) -> None:
        self.db.set_queue([])
        self.db.set_queue_position(-1)

    # ---- random play ------------------------------------------------

    def start_shuffle(self, folder: Path) -> bool:
        entries = collect_entries(folder, self.registry, self.db)
        if not entries:
            self.error = "No playable files here"
            return False
        self.shuffler = Shuffler(self.db, folder, entries)
        return self._next_shuffle()

    def stop_shuffle(self) -> None:
        self.shuffler = None

    def _next_shuffle(self) -> bool:
        for _ in range(len(self.shuffler.entries)):
            entry = self.shuffler.next()
            if entry is None:
                break
            if self._start(Path(entry[0]), entry[1]):
                return True
        self.shuffler = None
        return False

    # ---- transport --------------------------------------------------

    def toggle_pause(self) -> None:
        if self.current is None:
            if self.db.queue():
                self.play_queue_index(max(0, self.db.queue_position()))
            return
        self.paused = not self.paused

    def stop(self) -> None:
        with self._lock:
            if self.current is not None:
                self.current.song.close()
            self.current = None
            self._snapshots.clear()

    def next(self) -> bool:
        if self.shuffler:
            return self._next_shuffle()
        pos = self.db.queue_position()
        if self.play_queue_index(pos + 1):
            return True
        self.stop()
        return False

    def previous(self) -> bool:
        if self.current and self.position() > 3.0 or self.shuffler:
            self.seek(0.0)
            return True
        pos = self.db.queue_position()
        if pos > 0:
            return self.play_queue_index(pos - 1)
        self.seek(0.0)
        return True

    def seek(self, seconds: float) -> None:
        with self._lock:
            if self.current is None:
                return
            self.current.song.seek(seconds)
            self._snapshots.clear()
            self._ended = False

    def select_subsong(self, index: int) -> bool:
        if self.current is None or not 0 <= index < self.current.song.subsong_count:
            return False
        path = self.current.path
        ok = self._start(path, index)
        if ok and not self.shuffler and self.current.subsong_id is not None:
            queue = self.db.queue()
            pos = self.db.queue_position()
            if 0 <= pos < len(queue):
                queue[pos] = self.current.subsong_id
                self.db.set_queue(queue)
        return ok

    def set_rating(self, rating: int | None) -> None:
        if self.current and self.current.subsong_id is not None:
            self.db.set_rating(self.current.subsong_id, rating)

    def rating(self) -> int | None:
        if self.current and self.current.subsong_id is not None:
            row = self.db.subsong(self.current.subsong_id)
            return row.rating if row else None
        return None

    def update(self) -> None:
        """Call once per UI frame: counts plays and moves on when a track ends."""
        now = self.current
        if now is None:
            return
        with self._lock:
            position = now.song.position()
        if not self._counted and now.subsong_id is not None and (
                self._ended or position >= self.play_count_seconds):
            self.db.record_play(now.subsong_id)
            self._counted = True
        if self._ended:
            self.next()

    def close(self) -> None:
        self.output.close()
        self.stop()
