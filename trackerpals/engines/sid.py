"""libsidplayfp engine for C64 SID files, through the small C shim in ../native."""

from __future__ import annotations

import ctypes
import hashlib
from ctypes import c_char_p, c_int, c_uint, c_void_p
from pathlib import Path

import numpy as np

from .base import Engine, EngineError, ProbeResult, Song, SubsongInfo, load_library, note_name

NATIVE_DIR = Path(__file__).resolve().parent.parent / "native"
FADE_SECONDS = 3.0
PAL_CLOCK = 985248.0
NTSC_CLOCK = 1022727.0

_lib = None


def _load():
    global _lib
    if _lib is not None:
        return _lib
    lib = load_library(["tpsid"], extra_dirs=[NATIVE_DIR])
    if lib is None:
        return None
    sig = {
        "tp_sid_open": (c_void_p, [c_char_p, c_int, c_char_p, c_char_p, c_int]),
        "tp_sid_song_count": (c_int, [c_void_p]),
        "tp_sid_start_song": (c_int, [c_void_p]),
        "tp_sid_sid_count": (c_int, [c_void_p]),
        "tp_sid_info_string": (c_char_p, [c_void_p, c_int]),
        "tp_sid_format": (c_char_p, [c_void_p]),
        "tp_sid_select": (c_int, [c_void_p, c_int, c_char_p, c_int]),
        "tp_sid_play": (c_int, [c_void_p, c_void_p, c_int]),
        "tp_sid_time_ms": (c_uint, [c_void_p]),
        "tp_sid_status": (c_int, [c_void_p, c_int, c_void_p]),
        "tp_sid_mute": (None, [c_void_p, c_int, c_int, c_int]),
        "tp_sid_is_pal": (c_int, [c_void_p]),
        "tp_sid_close": (None, [c_void_p]),
    }
    for name, (restype, argtypes) in sig.items():
        fn = getattr(lib, name)
        fn.restype = restype
        fn.argtypes = argtypes
    _lib = lib
    return lib


def available() -> bool:
    return _load() is not None


class SongLengths:
    """HVSC Songlengths.md5 lookup: full-file MD5 -> list of seconds per subsong."""

    def __init__(self, path: Path | None):
        self._table: dict[str, list[float]] = {}
        if path and Path(path).is_file():
            for line in Path(path).read_text("latin-1").splitlines():
                line = line.strip()
                if not line or line.startswith((";", "[")) or "=" not in line:
                    continue
                digest, times = line.split("=", 1)
                self._table[digest.strip().lower()] = [self._parse(t) for t in times.split()]

    @staticmethod
    def _parse(text: str) -> float:
        text = text.split("(")[0]
        minutes, _, seconds = text.partition(":")
        try:
            return int(minutes) * 60 + float(seconds or 0)
        except ValueError:
            return 0.0

    def lookup(self, data: bytes) -> list[float] | None:
        if not self._table:
            return None
        return self._table.get(hashlib.md5(data).hexdigest())


def _s(value: bytes | None) -> str:
    return value.decode("latin-1", "replace").strip() if value else ""


class _Tune:
    def __init__(self, path: Path, sample_rate: int, rom_dir: Path | None):
        lib = _load()
        if lib is None:
            raise EngineError("the SID shim is not built (run make in trackerpals/native)")
        err = ctypes.create_string_buffer(256)
        rom = str(rom_dir).encode() if rom_dir else b""
        self.handle = lib.tp_sid_open(str(path).encode(), sample_rate, rom, err, len(err))
        if not self.handle:
            raise EngineError(f"libsidplayfp could not open {path.name}: {_s(err.value)}")

    def select(self, song_1based: int):
        err = ctypes.create_string_buffer(256)
        if not _lib.tp_sid_select(self.handle, song_1based, err, len(err)):
            raise EngineError(f"libsidplayfp could not start song {song_1based}: {_s(err.value)}")

    def close(self):
        if self.handle:
            _lib.tp_sid_close(self.handle)
            self.handle = None


class SidSong(Song):
    def __init__(self, path: Path, subsong: int | None, sample_rate: int, rom_dir: Path | None,
                 lengths: SongLengths, default_seconds: float):
        self._tune = _Tune(path, sample_rate, rom_dir)
        self._rate = sample_rate
        h = self._tune.handle
        self.subsong_count = max(1, _lib.tp_sid_song_count(h))
        default = max(0, _lib.tp_sid_start_song(h) - 1)
        self.subsong = subsong if subsong is not None and 0 <= subsong < self.subsong_count else default
        self._tune.select(self.subsong + 1)
        self.format = "SID"
        base = _s(_lib.tp_sid_info_string(h, 0)) or path.stem
        self.title = f"{base} #{self.subsong + 1}" if self.subsong_count > 1 else base
        self.author = _s(_lib.tp_sid_info_string(h, 1))
        known = lengths.lookup(path.read_bytes())
        if known and self.subsong < len(known) and known[self.subsong] > 0:
            self.duration = known[self.subsong]
            self._fade = 0.0
        else:
            self.duration = default_seconds + FADE_SECONDS
            self._fade = FADE_SECONDS
        self._chips = max(1, _lib.tp_sid_sid_count(h))
        self.channel_names = [f"Voice {v + 1}" if self._chips == 1 else f"SID{c + 1} V{v + 1}"
                              for c in range(self._chips) for v in range(3)]
        self._clock = PAL_CLOCK if _lib.tp_sid_is_pal(h) else NTSC_CLOCK
        self._levels = [0.0] * len(self.channel_names)
        self._frames_out = 0
        self._buf = np.zeros((4096, 2), dtype=np.int16)

    def _seconds(self) -> float:
        return self._frames_out / self._rate

    def render(self, frames: int) -> np.ndarray:
        remaining = int((self.duration - self._seconds()) * self._rate)
        frames = max(0, min(frames, remaining))
        if frames == 0:
            return np.zeros((0, 2), dtype=np.int16)
        if frames > len(self._buf):
            self._buf = np.zeros((frames, 2), dtype=np.int16)
        got = _lib.tp_sid_play(self._tune.handle, self._buf.ctypes.data, frames * 2) // 2
        out = self._buf[:got].copy()
        start = self._seconds()
        self._frames_out += got
        if self._fade:
            fade_start = self.duration - self._fade
            if self._seconds() > fade_start:
                t = start + np.arange(got) / self._rate
                gain = np.clip((self.duration - t) / self._fade, 0.0, 1.0)
                out = (out * gain[:, None]).astype(np.int16)
        return out

    def position(self) -> float:
        return self._seconds()

    def seek(self, seconds: float) -> None:
        target = int(max(0.0, min(seconds, self.duration)) * self._rate)
        if target < self._frames_out:
            self._tune.select(self.subsong + 1)
            self._frames_out = 0
        scratch = np.zeros((8192, 2), dtype=np.int16)
        while self._frames_out < target:
            n = min(len(scratch), target - self._frames_out)
            got = _lib.tp_sid_play(self._tune.handle, scratch.ctypes.data, n * 2) // 2
            if got <= 0:
                break
            self._frames_out += got

    def _voices(self):
        regs = (ctypes.c_ubyte * 32)()
        for chip in range(self._chips):
            if not _lib.tp_sid_status(self._tune.handle, chip, regs):
                for _ in range(3):
                    yield 0, 0, 0, 0
                continue
            volume = regs[0x18] & 0x0F
            for v in range(3):
                base = v * 7
                freq = regs[base] | (regs[base + 1] << 8)
                yield freq, regs[base + 4], regs[base + 6] >> 4, volume

    def channel_levels(self) -> list[float]:
        for i, (freq, ctrl, sustain, volume) in enumerate(self._voices()):
            if ctrl & 0x01 and ctrl & 0xF0 and freq:
                self._levels[i] = max(0.25, sustain / 15.0) * (volume / 15.0 if volume else 1.0)
            else:
                self._levels[i] *= 0.8
        return list(self._levels)

    def channel_notes(self) -> list[str] | None:
        notes = []
        for freq, ctrl, _, _ in self._voices():
            if ctrl & 0x01 and ctrl & 0xF0 and freq:
                notes.append(note_name(freq * self._clock / 16777216.0))
            else:
                notes.append("---")
        return notes

    def close(self) -> None:
        self._tune.close()


class SidEngine(Engine):
    name = "libsidplayfp"

    def __init__(self, sample_rate: int = 48000, rom_dir: Path | None = None,
                 songlengths: Path | None = None, default_seconds: float = 180.0):
        self.sample_rate = sample_rate
        self.rom_dir = rom_dir
        self.lengths = SongLengths(songlengths)
        self.default_seconds = default_seconds

    def extensions(self) -> set[str]:
        return {"sid", "psid", "rsid"} if available() else set()

    def probe(self, path: Path) -> ProbeResult:
        tune = _Tune(path, self.sample_rate, self.rom_dir)
        try:
            h = tune.handle
            count = max(1, _lib.tp_sid_song_count(h))
            known = self.lengths.lookup(Path(path).read_bytes()) or []
            subsongs = [SubsongInfo(i, "", known[i] if i < len(known) and known[i] > 0 else None)
                        for i in range(count)]
            return ProbeResult(
                format="SID",
                title=_s(_lib.tp_sid_info_string(h, 0)),
                author=_s(_lib.tp_sid_info_string(h, 1)),
                channels=3 * max(1, _lib.tp_sid_sid_count(h)),
                default_subsong=max(0, _lib.tp_sid_start_song(h) - 1),
                subsongs=subsongs,
            )
        finally:
            tune.close()

    def open(self, path: Path, subsong: int | None = None) -> Song:
        return SidSong(Path(path), subsong, self.sample_rate, self.rom_dir, self.lengths, self.default_seconds)
