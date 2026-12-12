"""Settings, read from ~/.config/trackerpals/config.toml when it exists."""

from __future__ import annotations

import os
import tomllib
from dataclasses import dataclass, field
from pathlib import Path


def _xdg(var: str, fallback: str) -> Path:
    return Path(os.environ.get(var) or Path.home() / fallback)


CONFIG_DIR = _xdg("XDG_CONFIG_HOME", ".config") / "trackerpals"
DATA_DIR = _xdg("XDG_DATA_HOME", ".local/share") / "trackerpals"


@dataclass
class Config:
    # Folders shown under Home. USB drives mounted under usb_mount_dirs are added automatically.
    roots: list[Path] = field(default_factory=lambda: [Path.home() / "Music"])
    usb_mount_dirs: list[Path] = field(default_factory=lambda: [Path("/media")])
    db_path: Path = DATA_DIR / "library.db"
    sample_rate: int = 48000
    # Length used when a file doesn't say how long it is (most SID and many console rips).
    default_song_seconds: float = 180.0
    # Seconds a track must play before it counts as played.
    play_count_seconds: float = 30.0
    # Extra delay for the visuals, on top of what the audio device reports (useful for Bluetooth).
    visual_delay_ms: int = 0
    # Folder holding C64 ROMs named kernal, basic, chargen (only some RSID tunes need them).
    sid_rom_dir: Path | None = None
    # HVSC Songlengths.md5 for exact SID durations.
    songlengths: Path | None = None
    # Audio output device name (as sounddevice lists it); None = system default (PipeWire).
    audio_device: str | None = None
    fullscreen: bool = True
    # Turn the picture clockwise by 0/90/180/270 degrees, for panels mounted sideways.
    # The HyperPixel 4.0 is a 480x800 portrait panel, so landscape needs 90 or 270.
    rotate: int = 0
    window_size: tuple[int, int] = (800, 480)

    @classmethod
    def load(cls, path: Path | None = None) -> "Config":
        path = path or CONFIG_DIR / "config.toml"
        cfg = cls()
        if not path.is_file():
            return cfg
        data = tomllib.loads(path.read_text())
        for key, value in data.items():
            if not hasattr(cfg, key):
                continue
            if key in ("roots", "usb_mount_dirs"):
                value = [Path(os.path.expanduser(v)) for v in value]
            elif key in ("db_path", "sid_rom_dir", "songlengths"):
                value = Path(os.path.expanduser(value)) if value else None
            elif key == "window_size":
                value = tuple(value)
            setattr(cfg, key, value)
        return cfg

    def all_roots(self) -> list[Path]:
        """Configured roots that exist, then any mounted USB drives."""
        found = [r for r in self.roots if r.is_dir()]
        for base in self.usb_mount_dirs:
            if not base.is_dir():
                continue
            # Raspberry Pi OS mounts at /media/<user>/<label>; our udev rule uses /media/usb-<uuid>.
            try:
                for entry in sorted(base.iterdir()):
                    if not entry.is_dir():
                        continue
                    if os.path.ismount(entry):
                        found.append(entry)
                    else:
                        found.extend(sorted(p for p in entry.iterdir()
                                            if p.is_dir() and os.path.ismount(p)))
            except OSError:
                continue
        return found
