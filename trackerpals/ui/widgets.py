"""Touch widgets: buttons, a kinetic scrolling list with a scroll indicator,
marquee text, format chips and star ratings."""

from __future__ import annotations

import math
import time
from dataclasses import dataclass
from typing import Any, Callable

import pygame

from . import theme

DRAG_THRESHOLD = 12  # px of movement before a touch counts as a drag, not a tap


# ---- drawing helpers ---------------------------------------------------

def marquee_offset(overflow: int, t: float, speed: float = 40.0, pause: float = 1.5) -> int:
    """How far to shift text that is ``overflow`` px too wide, at time t.

    Waits, scrolls to the end, waits, then jumps back to the start.
    """
    if overflow <= 0:
        return 0
    travel = overflow / speed
    cycle = pause + travel + pause
    phase = t % cycle
    if phase < pause:
        return 0
    if phase < pause + travel:
        return int((phase - pause) * speed)
    return overflow


def draw_marquee(surface: pygame.Surface, s: str, rect: pygame.Rect, size: int, colour=theme.TEXT,
                 t: float = 0.0, bold: bool = False, mono: bool = False) -> None:
    img = theme.text(s, size, colour, mono=mono, bold=bold)
    y = rect.y + (rect.h - img.get_height()) // 2
    overflow = img.get_width() - rect.w
    offset = marquee_offset(overflow, t)
    prev = surface.get_clip()
    surface.set_clip(rect.clip(prev) if prev else rect)
    surface.blit(img, (rect.x - offset, y))
    surface.set_clip(prev)


def draw_chip(surface: pygame.Surface, label: str, right: int, cy: int, size: int, pad: int) -> int:
    """Format chip with its right edge at ``right``. Returns its left edge."""
    img = theme.text(label, size, theme.TEXT, bold=True)
    w = img.get_width() + pad * 2
    h = img.get_height() + pad
    rect = pygame.Rect(right - w, cy - h // 2, w, h)
    pygame.draw.rect(surface, theme.chip_colour(label), rect, border_radius=h // 2)
    surface.blit(img, (rect.x + pad, rect.y + (h - img.get_height()) // 2))
    return rect.x


def star_points(cx: float, cy: float, r: float) -> list[tuple[float, float]]:
    pts = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        rr = r if i % 2 == 0 else r * 0.45
        pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
    return pts


def draw_stars(surface: pygame.Surface, rating: int | None, x: int, cy: int, r: int, gap: int,
               show_empty: bool = True) -> pygame.Rect:
    """Five stars starting at x. Returns the area they cover (for hit testing)."""
    for i in range(5):
        cx = x + r + i * (2 * r + gap)
        filled = rating is not None and i < rating
        if filled:
            pygame.draw.polygon(surface, theme.STAR, star_points(cx, cy, r))
        elif show_empty:
            pygame.draw.polygon(surface, theme.STAR_OFF, star_points(cx, cy, r), 1)
    return pygame.Rect(x, cy - r, 5 * 2 * r + 4 * gap, 2 * r)


def star_hit(area: pygame.Rect, x: int) -> int:
    """Which star (1-5) an x coordinate falls on."""
    return max(1, min(5, int((x - area.x) / max(1, area.w) * 5) + 1))


def draw_icon(surface: pygame.Surface, name: str, rect: pygame.Rect, colour=theme.TEXT) -> None:
    """Simple vector icons, so no icon font is needed."""
    cx, cy = rect.center
    s = min(rect.w, rect.h) // 4
    if name == "play":
        pygame.draw.polygon(surface, colour, [(cx - s * 0.8, cy - s), (cx - s * 0.8, cy + s), (cx + s, cy)])
    elif name == "pause":
        w = max(2, s // 2)
        pygame.draw.rect(surface, colour, (cx - s * 0.8, cy - s, w, 2 * s))
        pygame.draw.rect(surface, colour, (cx + s * 0.8 - w, cy - s, w, 2 * s))
    elif name in ("next", "prev"):
        d = 1 if name == "next" else -1
        tip = cx + d * s
        pygame.draw.polygon(surface, colour, [(cx - d * s, cy - s), (cx - d * s, cy + s), (tip, cy)])
        pygame.draw.rect(surface, colour, (min(tip, tip + d * max(2, s // 3)), cy - s, max(2, s // 3), 2 * s))
    elif name == "folder":
        w, h = s * 2.4, s * 1.8
        body = pygame.Rect(0, 0, w, h)
        body.center = (cx, cy + s * 0.15)
        tab = pygame.Rect(body.x, body.y - s * 0.35, w * 0.45, s * 0.5)
        pygame.draw.rect(surface, colour, tab, border_radius=2)
        pygame.draw.rect(surface, colour, body, border_radius=3)
    elif name == "note":
        pygame.draw.circle(surface, colour, (cx - s * 0.5, cy + s * 0.6), s * 0.45)
        pygame.draw.line(surface, colour, (cx - s * 0.1, cy + s * 0.6), (cx - s * 0.1, cy - s), max(2, s // 4))
        pygame.draw.line(surface, colour, (cx - s * 0.1, cy - s), (cx + s * 0.7, cy - s * 0.5), max(2, s // 4))
    elif name == "check":
        pygame.draw.lines(surface, colour, False, [(cx - s, cy), (cx - s * 0.2, cy + s * 0.8), (cx + s, cy - s * 0.8)],
                          max(2, s // 3))
    elif name == "drive":
        body = pygame.Rect(0, 0, s * 2.6, s * 1.4)
        body.center = (cx, cy)
        pygame.draw.rect(surface, colour, body, 2, border_radius=3)
        pygame.draw.circle(surface, colour, (body.right - s * 0.5, cy), max(2, s // 4))


# ---- buttons -------------------------------------------------------------

@dataclass
class Button:
    label: str
    action: Callable[[], Any]
    icon: str | None = None
    active: bool = False  # drawn highlighted (e.g. Random while on)
    enabled: bool = True
    rect: pygame.Rect = None  # set by layout

    def draw(self, surface: pygame.Surface, sc: theme.Scale) -> None:
        bg = theme.ACCENT_DIM if self.active else theme.PANEL_HI
        pygame.draw.rect(surface, bg, self.rect, border_radius=sc(10))
        colour = theme.TEXT if self.enabled else theme.TEXT_DIM
        if self.icon and not self.label:
            draw_icon(surface, self.icon, self.rect, colour)
            return
        img = theme.text(self.label, sc(17), colour, bold=True)
        surface.blit(img, img.get_rect(center=self.rect.center))

    def width_for(self, sc: theme.Scale) -> int:
        if self.icon and not self.label:
            return sc(64)
        return theme.text(self.label, sc(17), bold=True).get_width() + sc(28)


def layout_row(buttons: list[Button], right: int, y: int, h: int, gap: int, sc: theme.Scale) -> int:
    """Lay buttons out right-aligned ending at ``right``. Returns the left edge used."""
    x = right
    for b in reversed(buttons):
        w = b.width_for(sc)
        x -= w
        b.rect = pygame.Rect(x, y, w, h)
        x -= gap
    return x + gap


def hit_button(buttons: list[Button], pos) -> Button | None:
    for b in buttons:
        if b.rect is not None and b.rect.collidepoint(pos) and b.enabled:
            return b
    return None


# ---- scrolling list ----------------------------------------------------

class ScrollList:
    """A vertical list you flick through. Rows are drawn by a callback.

    Touches are tracked by the owning screen and fed in as press/move/release.
    """

    def __init__(self, row_height: int, draw_row: Callable, on_tap: Callable, sc: theme.Scale):
        self.row_height = row_height
        self.draw_row = draw_row
        self.on_tap = on_tap
        self.sc = sc
        self.items: list = []
        self.rect = pygame.Rect(0, 0, 0, 0)
        self.offset = 0.0
        self.velocity = 0.0
        self._press = None  # (pos, offset at press, time)
        self._dragging = False
        self._thumb_drag = False
        self._last_move = None
        self.started = time.monotonic()

    def set_items(self, items: list, keep_offset: bool = False) -> None:
        self.items = items
        if not keep_offset:
            self.offset = 0.0
            self.started = time.monotonic()
        self._clamp()

    @property
    def content_height(self) -> int:
        return len(self.items) * self.row_height

    def _max_offset(self) -> float:
        return max(0.0, self.content_height - self.rect.h)

    def _clamp(self):
        self.offset = max(0.0, min(self.offset, self._max_offset()))

    def _indicator_area(self) -> pygame.Rect:
        w = self.sc(28)
        return pygame.Rect(self.rect.right - w, self.rect.y, w, self.rect.h)

    def press(self, pos) -> bool:
        if not self.rect.collidepoint(pos):
            return False
        self.velocity = 0.0
        self._press = (pos, self.offset, time.monotonic())
        self._dragging = False
        self._thumb_drag = self.content_height > self.rect.h and self._indicator_area().collidepoint(pos)
        self._last_move = (pos[1], time.monotonic())
        if self._thumb_drag:
            self._jump_to(pos[1])
        return True

    def _jump_to(self, y: int):
        frac = (y - self.rect.y) / max(1, self.rect.h)
        self.offset = frac * self._max_offset()
        self._clamp()

    def move(self, pos) -> None:
        if self._press is None:
            return
        if self._thumb_drag:
            self._jump_to(pos[1])
            return
        start, start_offset, _ = self._press
        dy = pos[1] - start[1]
        if not self._dragging and abs(dy) > DRAG_THRESHOLD:
            self._dragging = True
        if self._dragging:
            self.offset = start_offset - dy
            self._clamp()
            now = time.monotonic()
            last_y, last_t = self._last_move
            if now > last_t:
                self.velocity = -(pos[1] - last_y) / (now - last_t)
            self._last_move = (pos[1], now)

    def release(self, pos) -> None:
        if self._press is None:
            return
        was_drag = self._dragging or self._thumb_drag
        self._press = None
        self._dragging = False
        self._thumb_drag = False
        if was_drag:
            if self._last_move and time.monotonic() - self._last_move[1] > 0.1:
                self.velocity = 0.0
            return
        self.velocity = 0.0
        index = int((pos[1] - self.rect.y + self.offset) // self.row_height)
        if 0 <= index < len(self.items):
            row_rect = self.row_rect(index)
            self.on_tap(self.items[index], pos[0] - row_rect.x, index)

    def update(self, dt: float) -> None:
        if self._press is None and abs(self.velocity) > 5:
            self.offset += self.velocity * dt
            self.velocity *= math.pow(0.05, dt)  # friction
            before = self.offset
            self._clamp()
            if self.offset != before:
                self.velocity = 0.0

    def row_rect(self, index: int) -> pygame.Rect:
        y = self.rect.y + index * self.row_height - int(self.offset)
        return pygame.Rect(self.rect.x, y, self.rect.w - self.sc(16), self.row_height)

    def scroll_to(self, index: int) -> None:
        self.offset = index * self.row_height - self.rect.h / 2 + self.row_height / 2
        self._clamp()

    def draw(self, surface: pygame.Surface) -> None:
        prev = surface.get_clip()
        surface.set_clip(self.rect)
        t = time.monotonic() - self.started
        first = max(0, int(self.offset // self.row_height))
        last = min(len(self.items), first + self.rect.h // self.row_height + 2)
        for i in range(first, last):
            rect = self.row_rect(i)
            if i % 2:
                pygame.draw.rect(surface, theme.ROW_ALT, rect.inflate(self.sc(16), 0).move(self.sc(8), 0))
            self.draw_row(surface, self.items[i], rect, t)
        surface.set_clip(prev)
        self._draw_indicator(surface)

    def _draw_indicator(self, surface: pygame.Surface) -> None:
        total = self.content_height
        if total <= self.rect.h:
            return
        track_w = self.sc(6)
        track = pygame.Rect(self.rect.right - track_w - self.sc(4), self.rect.y + self.sc(4),
                            track_w, self.rect.h - self.sc(8))
        pygame.draw.rect(surface, theme.PANEL_HI, track, border_radius=track_w // 2)
        h = max(self.sc(28), int(track.h * self.rect.h / total))
        y = track.y + int((track.h - h) * (self.offset / max(1.0, self._max_offset())))
        pygame.draw.rect(surface, theme.ACCENT, (track.x, y, track_w, h), border_radius=track_w // 2)
