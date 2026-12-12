"""Picks the right playback engine for a file from its extension."""

from __future__ import annotations

from pathlib import Path

from .base import Engine, EngineError, PatternWindow, ProbeResult, Song, SubsongInfo
from .gme import GmeEngine
from .openmpt import OpenMptEngine
from .sid import SidEngine

__all__ = [
    "Engine", "EngineError", "PatternWindow", "ProbeResult", "Registry", "Song", "SubsongInfo",
]


def extension_of(path: Path | str) -> str:
    """Lower-case extension without the dot.

    Amiga-style names put the format first ("mod.songname"); those are
    recognised too when the suffix itself is not a known format.
    """
    name = Path(path).name.lower()
    if "." not in name:
        return ""
    return name.rsplit(".", 1)[1]


def _prefix_of(path: Path | str) -> str:
    name = Path(path).name.lower()
    return name.split(".", 1)[0] if "." in name else ""


class Registry:
    """Maps extensions to engines. Earlier engines win when two claim one extension."""

    def __init__(self, engines: list[Engine]):
        self.engines = engines
        self._by_ext: dict[str, Engine] = {}
        for engine in engines:
            for ext in engine.extensions():
                self._by_ext.setdefault(ext, engine)

    @classmethod
    def default(cls, sample_rate: int = 48000, default_seconds: float = 180.0,
                sid_rom_dir: Path | None = None, songlengths: Path | None = None) -> "Registry":
        return cls([
            SidEngine(sample_rate, sid_rom_dir, songlengths, default_seconds),
            GmeEngine(sample_rate, default_seconds),
            OpenMptEngine(sample_rate),
        ])

    def extensions(self) -> set[str]:
        return set(self._by_ext)

    def engine_for(self, path: Path | str) -> Engine | None:
        engine = self._by_ext.get(extension_of(path))
        if engine is None:
            engine = self._by_ext.get(_prefix_of(path))
        return engine

    def label_for(self, path: Path | str) -> str:
        """Text for the format chip: the extension the engine recognised."""
        ext = extension_of(path)
        if ext in self._by_ext:
            return ext.upper()
        prefix = _prefix_of(path)
        return prefix.upper() if prefix in self._by_ext else ext.upper()

    def display_name(self, path: Path | str) -> str:
        """File name without the format part the chip already shows.

        "song.mod" -> "song"; Amiga-style "mod.song" -> "song". Names whose
        extension no engine claims are left as they are.
        """
        name = Path(path).name
        if "." not in name:
            return name
        stem, ext = name.rsplit(".", 1)
        if ext.lower() in self._by_ext and stem:
            return stem
        prefix, rest = name.split(".", 1)
        if prefix.lower() in self._by_ext and rest:
            return rest
        return name

    def is_playable(self, path: Path | str) -> bool:
        return self.engine_for(path) is not None

    def probe(self, path: Path) -> ProbeResult:
        engine = self.engine_for(path)
        if engine is None:
            raise EngineError(f"no engine plays {Path(path).name}")
        return engine.probe(Path(path))

    def open(self, path: Path, subsong: int | None = None) -> Song:
        engine = self.engine_for(path)
        if engine is None:
            raise EngineError(f"no engine plays {Path(path).name}")
        return engine.open(Path(path), subsong)
