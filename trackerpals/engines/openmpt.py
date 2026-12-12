"""libopenmpt engine: MOD, XM, S3M, IT and the many other formats libopenmpt reads."""

from __future__ import annotations

import ctypes
from ctypes import c_char_p, c_double, c_float, c_int, c_int32, c_size_t, c_void_p
from pathlib import Path

import numpy as np

from .base import Engine, EngineError, PatternWindow, ProbeResult, Song, SubsongInfo, load_library

_lib = None


def _load():
    global _lib
    if _lib is not None:
        return _lib
    lib = load_library(["openmpt"])
    if lib is None:
        return None
    sig = {
        "openmpt_get_supported_extensions": (c_void_p, []),
        "openmpt_free_string": (None, [c_void_p]),
        "openmpt_module_create_from_memory2": (
            c_void_p,
            [c_void_p, c_size_t, c_void_p, c_void_p, c_void_p, c_void_p,
             ctypes.POINTER(c_int), ctypes.POINTER(c_void_p), c_void_p],
        ),
        "openmpt_module_destroy": (None, [c_void_p]),
        "openmpt_module_select_subsong": (c_int, [c_void_p, c_int32]),
        "openmpt_module_get_num_subsongs": (c_int32, [c_void_p]),
        "openmpt_module_get_duration_seconds": (c_double, [c_void_p]),
        "openmpt_module_get_position_seconds": (c_double, [c_void_p]),
        "openmpt_module_set_position_seconds": (c_double, [c_void_p, c_double]),
        "openmpt_module_read_interleaved_stereo": (c_size_t, [c_void_p, c_int32, c_size_t, c_void_p]),
        "openmpt_module_get_num_channels": (c_int32, [c_void_p]),
        "openmpt_module_get_metadata": (c_void_p, [c_void_p, c_char_p]),
        "openmpt_module_get_subsong_name": (c_void_p, [c_void_p, c_int32]),
        "openmpt_module_get_channel_name": (c_void_p, [c_void_p, c_int32]),
        "openmpt_module_get_current_pattern": (c_int32, [c_void_p]),
        "openmpt_module_get_current_row": (c_int32, [c_void_p]),
        "openmpt_module_get_pattern_num_rows": (c_int32, [c_void_p, c_int32]),
        "openmpt_module_format_pattern_row_channel": (
            c_void_p, [c_void_p, c_int32, c_int32, c_int32, c_size_t, c_int]),
        "openmpt_module_get_current_channel_vu_mono": (c_float, [c_void_p, c_int32]),
        "openmpt_module_set_repeat_count": (c_int, [c_void_p, c_int32]),
    }
    for name, (restype, argtypes) in sig.items():
        fn = getattr(lib, name)
        fn.restype = restype
        fn.argtypes = argtypes
    _lib = lib
    return lib


def _take_string(ptr: int | None) -> str:
    """Copy a libopenmpt-owned string into Python and free it."""
    if not ptr:
        return ""
    try:
        return ctypes.string_at(ptr).decode("utf-8", "replace")
    finally:
        _lib.openmpt_free_string(ptr)


def available() -> bool:
    return _load() is not None


class _Module:
    def __init__(self, path: Path):
        lib = _load()
        if lib is None:
            raise EngineError("libopenmpt is not installed")
        self._data = Path(path).read_bytes()
        buf = ctypes.create_string_buffer(self._data, len(self._data))
        err = c_int(0)
        msg = c_void_p()
        self.handle = lib.openmpt_module_create_from_memory2(
            buf, len(self._data), None, None, None, None, ctypes.byref(err), ctypes.byref(msg), None
        )
        if not self.handle:
            text = _take_string(msg.value) if msg.value else ""
            raise EngineError(f"libopenmpt could not open {path.name}: {text or err.value}")
        if msg.value:
            _take_string(msg.value)

    def meta(self, key: str) -> str:
        return _take_string(_lib.openmpt_module_get_metadata(self.handle, key.encode()))

    def close(self):
        if self.handle:
            _lib.openmpt_module_destroy(self.handle)
            self.handle = None


class OpenMptSong(Song):
    def __init__(self, path: Path, subsong: int | None, sample_rate: int):
        self._mod = _Module(path)
        self._rate = sample_rate
        h = self._mod.handle
        self.subsong_count = max(1, _lib.openmpt_module_get_num_subsongs(h))
        self.subsong = subsong if subsong is not None and 0 <= subsong < self.subsong_count else 0
        _lib.openmpt_module_select_subsong(h, self.subsong)
        _lib.openmpt_module_set_repeat_count(h, 0)
        self.format = (self._mod.meta("type") or path.suffix.lstrip(".")).upper()
        self.title = self._mod.meta("title").strip() or path.stem
        sub_name = _take_string(_lib.openmpt_module_get_subsong_name(h, self.subsong)).strip()
        if self.subsong_count > 1 and sub_name:
            self.title = f"{self.title}: {sub_name}"
        self.author = self._mod.meta("artist").strip()
        self.duration = _lib.openmpt_module_get_duration_seconds(h) or None
        n = _lib.openmpt_module_get_num_channels(h)
        self.channel_names = [
            _take_string(_lib.openmpt_module_get_channel_name(h, i)).strip() or f"{i + 1}"
            for i in range(n)
        ]
        self._pattern_cache: dict[int, list[list[str]]] = {}
        self._buf = np.zeros((4096, 2), dtype=np.int16)

    def render(self, frames: int) -> np.ndarray:
        if frames > len(self._buf):
            self._buf = np.zeros((frames, 2), dtype=np.int16)
        got = _lib.openmpt_module_read_interleaved_stereo(
            self._mod.handle, self._rate, frames, self._buf.ctypes.data
        )
        return self._buf[:got].copy()

    def position(self) -> float:
        return _lib.openmpt_module_get_position_seconds(self._mod.handle)

    def seek(self, seconds: float) -> None:
        _lib.openmpt_module_set_position_seconds(self._mod.handle, max(0.0, seconds))

    def channel_levels(self) -> list[float]:
        h = self._mod.handle
        return [min(1.0, _lib.openmpt_module_get_current_channel_vu_mono(h, i))
                for i in range(len(self.channel_names))]

    def _pattern_rows(self, pattern: int) -> list[list[str]]:
        rows = self._pattern_cache.get(pattern)
        if rows is None:
            h = self._mod.handle
            n_rows = _lib.openmpt_module_get_pattern_num_rows(h, pattern)
            rows = [
                [_take_string(_lib.openmpt_module_format_pattern_row_channel(h, pattern, r, c, 0, 1))
                 for c in range(len(self.channel_names))]
                for r in range(n_rows)
            ]
            if len(self._pattern_cache) > 32:
                self._pattern_cache.clear()
            self._pattern_cache[pattern] = rows
        return rows

    def pattern_window(self, before: int, after: int) -> PatternWindow | None:
        h = self._mod.handle
        pattern = _lib.openmpt_module_get_current_pattern(h)
        row = _lib.openmpt_module_get_current_row(h)
        rows = self._pattern_rows(pattern)
        if not rows:
            return None
        first = max(0, row - before)
        last = min(len(rows), row + after + 1)
        return PatternWindow(pattern=pattern, current_row=row, first_row=first, rows=rows[first:last])

    def close(self) -> None:
        self._mod.close()


class OpenMptEngine(Engine):
    name = "libopenmpt"

    def __init__(self, sample_rate: int = 48000):
        self.sample_rate = sample_rate
        self._exts: set[str] | None = None

    def extensions(self) -> set[str]:
        if self._exts is None:
            lib = _load()
            if lib is None:
                self._exts = set()
            else:
                raw = _take_string(lib.openmpt_get_supported_extensions())
                self._exts = {e.strip().lower() for e in raw.split(";") if e.strip()}
        return self._exts

    def probe(self, path: Path) -> ProbeResult:
        mod = _Module(path)
        try:
            h = mod.handle
            count = max(1, _lib.openmpt_module_get_num_subsongs(h))
            subsongs = []
            for i in range(count):
                _lib.openmpt_module_select_subsong(h, i)
                name = _take_string(_lib.openmpt_module_get_subsong_name(h, i)).strip()
                subsongs.append(SubsongInfo(i, name, _lib.openmpt_module_get_duration_seconds(h) or None))
            return ProbeResult(
                format=(mod.meta("type") or path.suffix.lstrip(".")).upper(),
                title=mod.meta("title").strip(),
                author=mod.meta("artist").strip(),
                channels=_lib.openmpt_module_get_num_channels(h),
                default_subsong=0,
                subsongs=subsongs,
            )
        finally:
            mod.close()

    def open(self, path: Path, subsong: int | None = None) -> Song:
        return OpenMptSong(Path(path), subsong, self.sample_rate)
