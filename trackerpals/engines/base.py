"""Common interface every playback engine implements.

An engine knows a set of file extensions. ``probe`` reads a file's metadata
without playing it (used by the library scanner); ``open`` returns a ``Song``
that renders audio for one subsong.
"""

from __future__ import annotations

import ctypes.util
import ctypes
from abc import ABC, abstractmethod
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np


class EngineError(Exception):
    """A file could not be opened or played."""


@dataclass
class SubsongInfo:
    index: int  # 0-based
    title: str = ""
    duration: float | None = None  # seconds; None when the format can't tell


@dataclass
class ProbeResult:
    format: str  # short label shown on the chip, e.g. "MOD", "SID", "NSF"
    title: str = ""
    author: str = ""
    channels: int = 0
    default_subsong: int = 0
    subsongs: list[SubsongInfo] = field(default_factory=list)


@dataclass
class PatternWindow:
    """A slice of pattern text around the playing row, for the scrolling view."""

    pattern: int
    current_row: int
    first_row: int
    rows: list[list[str]]  # rows[r][channel] -> cell text


class Song(ABC):
    """One playing subsong. Not thread safe: the player serialises calls."""

    format: str = ""
    title: str = ""
    author: str = ""
    subsong: int = 0
    subsong_count: int = 1
    duration: float | None = None
    channel_names: list[str]

    @abstractmethod
    def render(self, frames: int) -> np.ndarray:
        """Return up to ``frames`` stereo int16 frames, shape (n, 2).

        Fewer frames (possibly zero) means the song has ended.
        """

    @abstractmethod
    def position(self) -> float:
        """Seconds played so far."""

    @abstractmethod
    def seek(self, seconds: float) -> None: ...

    def channel_levels(self) -> list[float]:
        """Per-channel loudness 0..1 for the meters. Empty if unknown."""
        return []

    def pattern_window(self, before: int, after: int) -> PatternWindow | None:
        """Pattern text around the current row, or None for formats without patterns."""
        return None

    def channel_notes(self) -> list[str] | None:
        """Current note per channel (e.g. "C-4") for formats without patterns."""
        return None

    def close(self) -> None:
        pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


class Engine(ABC):
    name: str = ""

    @abstractmethod
    def extensions(self) -> set[str]:
        """Lower-case extensions without the dot."""

    @abstractmethod
    def probe(self, path: Path) -> ProbeResult: ...

    @abstractmethod
    def open(self, path: Path, subsong: int | None = None) -> Song: ...


def load_library(names: list[str], extra_dirs: list[Path] | None = None) -> ctypes.CDLL | None:
    """Load the first shared library that exists, or None if none do."""
    for directory in extra_dirs or []:
        for name in names:
            for candidate in directory.glob(f"lib{name}.so*"):
                try:
                    return ctypes.CDLL(str(candidate))
                except OSError:
                    continue
    for name in names:
        found = ctypes.util.find_library(name)
        for candidate in filter(None, [found, f"lib{name}.so", f"lib{name}.so.0"]):
            try:
                return ctypes.CDLL(candidate)
            except OSError:
                continue
    return None


NOTE_NAMES = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"]


def note_name(freq_hz: float) -> str:
    """Nearest note name for a frequency, e.g. 440.0 -> "A-4"."""
    if freq_hz <= 0:
        return "---"
    midi = round(69 + 12 * np.log2(freq_hz / 440.0))
    if midi < 0 or midi > 127:
        return "---"
    return f"{NOTE_NAMES[midi % 12]}{midi // 12 - 1}"
