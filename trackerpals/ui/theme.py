"""Colours, fonts and sizing. Everything is laid out for a 480 px tall
landscape screen and scaled to whatever screen is attached."""

from __future__ import annotations

from functools import lru_cache

import pygame

BG = (16, 18, 24)
PANEL = (28, 32, 42)
PANEL_HI = (40, 46, 60)
ROW_ALT = (21, 24, 32)
TEXT = (232, 236, 244)
TEXT_DIM = (140, 148, 166)
ACCENT = (255, 176, 64)
ACCENT_DIM = (130, 90, 34)
GOOD = (96, 206, 140)
DANGER = (232, 96, 96)
STAR = (255, 200, 64)
STAR_OFF = (70, 76, 92)
METER = (64, 156, 255)
METER_HOT = (255, 120, 80)
CURRENT_ROW = (52, 44, 28)

# Chip colours by format family, so a glance tells MOD from SID from NSF.
CHIP_COLOURS = {
    "MOD": (70, 130, 220), "XM": (90, 110, 230), "S3M": (60, 150, 200), "IT": (110, 100, 220),
    "SID": (150, 100, 210), "PSID": (150, 100, 210), "RSID": (150, 100, 210),
    "NSF": (210, 70, 70), "NSFE": (210, 70, 70), "SPC": (90, 170, 110), "GBS": (120, 160, 60),
    "VGM": (50, 140, 170), "VGZ": (50, 140, 170),
}
CHIP_DEFAULT = (100, 110, 130)

_FONT_CANDIDATES = ["dejavusans", "notosans", "freesans", "liberationsans"]
_MONO_CANDIDATES = ["dejavusansmono", "notosansmono", "freemono", "liberationmono"]


class Scale:
    def __init__(self, height: int):
        self.k = height / 480.0

    def __call__(self, px: float) -> int:
        return max(1, int(round(px * self.k)))


def _match(candidates: list[str]) -> str | None:
    for name in candidates:
        path = pygame.font.match_font(name)
        if path:
            return path
    return None


@lru_cache(maxsize=None)
def font(size: int, mono: bool = False, bold: bool = False) -> pygame.font.Font:
    path = _match(_MONO_CANDIDATES if mono else _FONT_CANDIDATES)
    f = pygame.font.Font(path, size)
    f.set_bold(bold)
    return f


_text_cache: dict[tuple, pygame.Surface] = {}


def text(s: str, size: int, colour=TEXT, mono: bool = False, bold: bool = False) -> pygame.Surface:
    """Rendered text, cached: drawing the same strings every frame is cheap."""
    key = (s, size, colour, mono, bold)
    surf = _text_cache.get(key)
    if surf is None:
        if len(_text_cache) > 4000:
            _text_cache.clear()
        surf = font(size, mono, bold).render(s, True, colour)
        _text_cache[key] = surf
    return surf


def reset_caches() -> None:
    """Forget fonts and rendered text (needed after pygame.quit())."""
    font.cache_clear()
    _text_cache.clear()


def chip_colour(label: str):
    return CHIP_COLOURS.get(label.upper(), CHIP_DEFAULT)
