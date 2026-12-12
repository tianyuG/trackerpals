"""Game_Music_Emu engine: NSF/NSFE, SPC, GBS, VGM/VGZ, HES, KSS, AY, SAP, GYM."""

from __future__ import annotations

import ctypes
from ctypes import c_char_p, c_int, c_void_p
from pathlib import Path

import numpy as np

from .base import Engine, EngineError, ProbeResult, Song, SubsongInfo, load_library

FADE_SECONDS = 8.0  # libgme's fixed fade length


class _GmeInfo(ctypes.Structure):
    _fields_ = (
        [("length", c_int), ("intro_length", c_int), ("loop_length", c_int), ("play_length", c_int)]
        + [(f"i{n}", c_int) for n in range(4, 16)]
        + [(name, c_char_p) for name in ("system", "game", "song", "author", "copyright", "comment", "dumper")]
        + [(f"s{n}", c_char_p) for n in range(7, 16)]
    )


_lib = None


def _load():
    global _lib
    if _lib is not None:
        return _lib
    lib = load_library(["gme"])
    if lib is None:
        return None
    sig = {
        "gme_open_file": (c_char_p, [c_char_p, ctypes.POINTER(c_void_p), c_int]),
        "gme_delete": (None, [c_void_p]),
        "gme_track_count": (c_int, [c_void_p]),
        "gme_start_track": (c_char_p, [c_void_p, c_int]),
        "gme_play": (c_char_p, [c_void_p, c_int, c_void_p]),
        "gme_track_ended": (c_int, [c_void_p]),
        "gme_tell": (c_int, [c_void_p]),
        "gme_seek": (c_char_p, [c_void_p, c_int]),
        "gme_set_fade": (None, [c_void_p, c_int]),
        "gme_track_info": (c_char_p, [c_void_p, ctypes.POINTER(ctypes.POINTER(_GmeInfo)), c_int]),
        "gme_free_info": (None, [ctypes.POINTER(_GmeInfo)]),
        "gme_voice_count": (c_int, [c_void_p]),
        "gme_voice_name": (c_char_p, [c_void_p, c_int]),
        "gme_type": (c_void_p, [c_void_p]),
        "gme_type_list": (ctypes.POINTER(c_void_p), []),
        "gme_type_extension": (c_char_p, [c_void_p]),
        "gme_ignore_silence": (None, [c_void_p, c_int]),
    }
    for name, (restype, argtypes) in sig.items():
        fn = getattr(lib, name)
        fn.restype = restype
        fn.argtypes = argtypes
    _lib = lib
    return lib


def available() -> bool:
    return _load() is not None


def _s(value: bytes | None) -> str:
    return value.decode("latin-1", "replace").strip() if value else ""


class _Emu:
    def __init__(self, path: Path, sample_rate: int):
        lib = _load()
        if lib is None:
            raise EngineError("libgme is not installed")
        self.handle = c_void_p()
        err = lib.gme_open_file(str(path).encode(), ctypes.byref(self.handle), sample_rate)
        if err:
            raise EngineError(f"libgme could not open {path.name}: {_s(err)}")

    def info(self, track: int) -> dict:
        out = ctypes.POINTER(_GmeInfo)()
        err = _lib.gme_track_info(self.handle, ctypes.byref(out), track)
        if err:
            return {"length": -1, "play_length": -1}
        try:
            i = out.contents
            return {
                "length": i.length, "intro_length": i.intro_length, "loop_length": i.loop_length,
                "play_length": i.play_length, "system": _s(i.system), "game": _s(i.game),
                "song": _s(i.song), "author": _s(i.author),
            }
        finally:
            _lib.gme_free_info(out)

    def format(self, path: Path) -> str:
        ext = _lib.gme_type_extension(_lib.gme_type(self.handle))
        return (_s(ext) or path.suffix.lstrip(".")).upper()

    def close(self):
        if self.handle:
            _lib.gme_delete(self.handle)
            self.handle = c_void_p()


def _track_seconds(info: dict, default_seconds: float) -> tuple[float, bool]:
    """(seconds before fade, whether the file said so)."""
    if info.get("length", -1) > 0:
        return info["length"] / 1000.0, True
    if info.get("loop_length", -1) > 0 and info.get("intro_length", -1) >= 0:
        return (info["intro_length"] + 2 * info["loop_length"]) / 1000.0, True
    return default_seconds, False


class GmeSong(Song):
    def __init__(self, path: Path, subsong: int | None, sample_rate: int, default_seconds: float):
        self._emu = _Emu(path, sample_rate)
        h = self._emu.handle
        self.subsong_count = max(1, _lib.gme_track_count(h))
        self.subsong = subsong if subsong is not None and 0 <= subsong < self.subsong_count else 0
        info = self._emu.info(self.subsong)
        err = _lib.gme_start_track(h, self.subsong)
        if err:
            self._emu.close()
            raise EngineError(f"libgme could not start track: {_s(err)}")
        seconds, _ = _track_seconds(info, default_seconds)
        _lib.gme_set_fade(h, int(seconds * 1000))
        self.duration = seconds + FADE_SECONDS
        self.format = self._emu.format(path)
        game = info.get("game", "")
        song = info.get("song", "")
        base = game or path.stem
        if song:
            self.title = f"{base}: {song}" if song != base else base
        elif self.subsong_count > 1:
            self.title = f"{base} #{self.subsong + 1}"
        else:
            self.title = base
        self.author = info.get("author", "")
        self.channel_names = [_s(_lib.gme_voice_name(h, i)) or str(i + 1)
                              for i in range(_lib.gme_voice_count(h))]
        self._buf = np.zeros((4096, 2), dtype=np.int16)

    def render(self, frames: int) -> np.ndarray:
        h = self._emu.handle
        if _lib.gme_track_ended(h):
            return np.zeros((0, 2), dtype=np.int16)
        if frames > len(self._buf):
            self._buf = np.zeros((frames, 2), dtype=np.int16)
        err = _lib.gme_play(h, frames * 2, self._buf.ctypes.data)
        if err:
            return np.zeros((0, 2), dtype=np.int16)
        return self._buf[:frames].copy()

    def position(self) -> float:
        return _lib.gme_tell(self._emu.handle) / 1000.0

    def seek(self, seconds: float) -> None:
        _lib.gme_seek(self._emu.handle, int(max(0.0, seconds) * 1000))

    def close(self) -> None:
        self._emu.close()


class GmeEngine(Engine):
    name = "Game_Music_Emu"

    def __init__(self, sample_rate: int = 48000, default_seconds: float = 180.0):
        self.sample_rate = sample_rate
        self.default_seconds = default_seconds
        self._exts: set[str] | None = None

    def extensions(self) -> set[str]:
        if self._exts is None:
            exts: set[str] = set()
            lib = _load()
            if lib is not None:
                types = lib.gme_type_list()
                i = 0
                while types[i]:
                    exts.add(_s(lib.gme_type_extension(types[i])).lower())
                    i += 1
                if "vgm" in exts:
                    exts.add("vgz")
                if "nsf" in exts:
                    exts.add("nsfe")
            exts.discard("")
            self._exts = exts
        return self._exts

    def probe(self, path: Path) -> ProbeResult:
        emu = _Emu(path, self.sample_rate)
        try:
            h = emu.handle
            count = max(1, _lib.gme_track_count(h))
            subsongs = []
            first = emu.info(0)
            for i in range(count):
                info = first if i == 0 else emu.info(i)
                seconds, known = _track_seconds(info, self.default_seconds)
                subsongs.append(SubsongInfo(i, info.get("song", ""), seconds + FADE_SECONDS if known else None))
            return ProbeResult(
                format=emu.format(path),
                title=first.get("game", ""),
                author=first.get("author", ""),
                channels=_lib.gme_voice_count(h),
                default_subsong=0,
                subsongs=subsongs,
            )
        finally:
            emu.close()

    def open(self, path: Path, subsong: int | None = None) -> Song:
        return GmeSong(Path(path), subsong, self.sample_rate, self.default_seconds)
