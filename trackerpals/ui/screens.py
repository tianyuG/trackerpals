"""The app's screens: file browser, Now Playing, playlists, queue."""

from __future__ import annotations

import time
from pathlib import Path
from typing import TYPE_CHECKING, Callable

import pygame

from . import theme
from .browser_model import SORT_LABELS, SORTS, Item, list_folder, list_roots, subsong_items
from .widgets import (Button, ScrollList, draw_chip, draw_icon, draw_marquee, draw_stars, hit_button,
                      layout_row, star_hit)

if TYPE_CHECKING:
    from .app import App


def fmt_time(seconds: float | None) -> str:
    if seconds is None:
        return "--:--"
    seconds = max(0, int(seconds))
    return f"{seconds // 60}:{seconds % 60:02d}"


def fmt_played(ts: float | None) -> str:
    if not ts:
        return "never"
    lt = time.localtime(ts)
    if lt.tm_year != time.localtime().tm_year:
        return time.strftime("%d %b %Y", lt)
    return time.strftime("%d %b %H:%M", lt)


class Screen:
    shows_mini_player = True

    def __init__(self, app: "App"):
        self.app = app
        self.sc = app.sc
        self.buttons: list[Button] = []
        self._pressed_button: Button | None = None

    @property
    def header_h(self) -> int:
        return self.sc(64)

    def content_rect(self) -> pygame.Rect:
        w, h = self.app.size
        bottom = h - (self.app.mini_bar_h if self.shows_mini_player and self.app.player.current else 0)
        return pygame.Rect(0, self.header_h, w, bottom - self.header_h)

    def on_show(self) -> None:
        pass

    def press(self, pos) -> None:
        self._pressed_button = hit_button(self.buttons, pos)

    def move(self, pos) -> None:
        pass

    def release(self, pos) -> None:
        b = self._pressed_button
        self._pressed_button = None
        if b is not None and b.rect.collidepoint(pos):
            b.action()

    def update(self, dt: float) -> None:
        pass

    def draw(self, surface: pygame.Surface) -> None:
        pass

    def draw_header(self, surface: pygame.Surface, title: str, left_buttons: list[Button],
                    right_buttons: list[Button]) -> None:
        w = self.app.size[0]
        sc = self.sc
        pygame.draw.rect(surface, theme.PANEL, (0, 0, w, self.header_h))
        pad, bh = sc(8), self.header_h - sc(16)
        x = pad
        for b in left_buttons:
            b.rect = pygame.Rect(x, pad, b.width_for(sc), bh)
            x = b.rect.right + pad
        left_edge = layout_row(right_buttons, w - pad, pad, bh, pad, sc) if right_buttons else w - pad
        self.buttons = left_buttons + right_buttons
        for b in self.buttons:
            b.draw(surface, sc)
        title_rect = pygame.Rect(x + sc(4), 0, max(0, left_edge - x - sc(12)), self.header_h)
        draw_marquee(surface, title, title_rect, sc(20), theme.TEXT, t=time.monotonic(), bold=True)


class ListScreen(Screen):
    """A screen that is mostly one scrolling list."""

    def __init__(self, app: "App", row_height: int = 64):
        super().__init__(app)
        self.list = ScrollList(self.sc(row_height), self.draw_row, self.tap_row, self.sc)

    def draw_row(self, surface, item, rect, t) -> None:
        raise NotImplementedError

    def tap_row(self, item, x: int, index: int) -> None:
        raise NotImplementedError

    def press(self, pos) -> None:
        super().press(pos)
        if self._pressed_button is None:
            self.list.press(pos)

    def move(self, pos) -> None:
        self.list.move(pos)

    def release(self, pos) -> None:
        if self._pressed_button is not None:
            super().release(pos)
        else:
            self.list.release(pos)

    def update(self, dt: float) -> None:
        self.list.rect = self.content_rect()
        self.list.update(dt)

    def draw_list(self, surface) -> None:
        self.list.rect = self.content_rect()
        self.list.draw(surface)
        if not self.list.items:
            img = theme.text(self.empty_text(), self.sc(18), theme.TEXT_DIM)
            surface.blit(img, img.get_rect(center=self.list.rect.center))

    def empty_text(self) -> str:
        return "Nothing here"


# ---- file browser -------------------------------------------------------

class BrowserScreen(ListScreen):
    def __init__(self, app: "App"):
        super().__init__(app)
        self.folder: Path | None = None  # None = list of library roots
        self.sort = app.db.get_setting("sort", "az")
        if self.sort not in SORTS:
            self.sort = "az"
        self.select_mode = False
        self.selected: dict[tuple[str, int | None], Item] = {}
        self.expanded: set[str] = set()
        self._roots_seen: list[Path] = []
        self._was_scanning = False
        self._last_refresh = 0.0
        self._last_root_check = 0.0
        self.refresh()

    # data

    def refresh(self, keep_offset: bool = False) -> None:
        self._last_refresh = time.monotonic()
        if self.folder is None:
            roots = self.app.config.all_roots()
            self._roots_seen = roots
            items = list_roots(roots, self.app.config.roots)
        else:
            items = []
            for item in list_folder(self.folder, self.app.registry, self.app.db, self.sort):
                items.append(item)
                if item.kind == "file" and str(item.path) in self.expanded:
                    item.expanded = True
                    items.extend(subsong_items(item, self.app.db))
        self.list.set_items(items, keep_offset)

    def on_show(self) -> None:
        self.refresh(keep_offset=True)

    def open_folder(self, folder: Path | None) -> None:
        self.folder = folder
        self.refresh()

    def root_of(self, path: Path) -> Path | None:
        for root in self._roots_seen or self.app.config.all_roots():
            if path == root or root in path.parents:
                return root
        return None

    def go_up(self) -> None:
        if self.folder is None:
            return
        root = self.root_of(self.folder)
        self.open_folder(None if root is None or self.folder == root else self.folder.parent)

    def cycle_sort(self) -> None:
        self.sort = SORTS[(SORTS.index(self.sort) + 1) % len(SORTS)]
        self.app.db.set_setting("sort", self.sort)
        self.refresh()

    def toggle_random(self) -> None:
        player = self.app.player
        if player.shuffler:
            player.stop_shuffle()
            self.app.toast("Random play off")
            return
        if self.folder is None:
            self.app.toast("Open a folder first")
            return
        if player.start_shuffle(self.folder):
            self.app.show_now_playing()
        else:
            self.app.toast(player.error or "Nothing to play")

    # selection

    def enter_select(self) -> None:
        self.select_mode = True
        self.selected.clear()

    def exit_select(self) -> None:
        self.select_mode = False
        self.selected.clear()

    def selected_items(self) -> list[tuple[Path, int | None]]:
        """Selected entries as (file, subsong) pairs; folders expand to every file in them."""
        out: list[tuple[Path, int | None]] = []
        registry = self.app.registry
        for item in self.selected.values():  # in the order they were picked, across folders
            if item.kind in ("dir", "root"):
                for p in sorted(item.path.rglob("*")):
                    if p.is_file() and not p.name.startswith(".") and registry.is_playable(p):
                        out.append((p, None))
            else:
                out.append((item.path, item.subsong))
        return out

    def _with_selection(self, fn: Callable[[list], None]) -> None:
        items = self.selected_items()
        if not items:
            self.app.toast("Nothing selected")
            return
        fn(items)
        self.exit_select()
        self.refresh(keep_offset=True)

    def new_playlist(self) -> None:
        def go(items):
            ids = self.app.player.ids_for(items)
            name = self.app.db.next_playlist_name()
            pid = self.app.db.create_playlist(name)
            self.app.db.add_to_playlist(pid, ids)
            self.app.toast(f"Made {name} with {len(ids)} tracks")
        self._with_selection(go)

    def add_to_playlist(self) -> None:
        items = self.selected_items()
        if not items:
            self.app.toast("Nothing selected")
            return

        def chosen(playlist):
            ids = self.app.player.ids_for(items)
            self.app.db.add_to_playlist(playlist.id, ids)
            self.app.toast(f"Added {len(ids)} to {playlist.name}")
            self.exit_select()
            self.refresh(keep_offset=True)

        self.app.push(PickPlaylistScreen(self.app, chosen))

    def enqueue(self, next_up: bool) -> None:
        def go(items):
            n = self.app.player.enqueue_paths(items, next_up)
            self.app.toast(f"{n} added {'to play next' if next_up else 'to the queue'}")
        self._with_selection(go)

    # layout of one row (shared by drawing and tapping)

    def _row_parts(self, item: Item, rect: pygame.Rect) -> dict[str, pygame.Rect]:
        sc = self.sc
        parts = {}
        x = rect.x + sc(10)
        if self.select_mode:
            parts["check"] = pygame.Rect(x, rect.centery - sc(14), sc(28), sc(28))
            x += sc(38)
        if item.kind == "subsong":
            x += sc(34)
        parts["icon"] = pygame.Rect(x, rect.y, sc(40), rect.h)
        x += sc(46)
        right = rect.right - sc(8)
        if item.kind in ("file", "subsong"):
            chip_w = theme.text(item.label or "?", sc(14), bold=True).get_width() + sc(16)
            parts["chip"] = pygame.Rect(right - chip_w, rect.y, chip_w, rect.h)
            right -= chip_w + sc(10)
        if item.kind == "file" and item.subsong_count > 1:
            parts["expand"] = pygame.Rect(right - sc(64), rect.y, sc(64), rect.h)
            right -= sc(72)
        if item.kind in ("file", "subsong"):  # reserved even when unrated, so columns line up
            parts["stars"] = pygame.Rect(right - sc(78), rect.y, sc(78), rect.h)
            right -= sc(86)
        if item.kind == "subsong" and item.duration:
            parts["duration"] = pygame.Rect(right - sc(56), rect.y, sc(56), rect.h)
            right -= sc(62)
        if item.kind in ("file", "subsong") and self.sort in ("recent", "least"):
            parts["played"] = pygame.Rect(right - sc(118), rect.y, sc(118), rect.h)
            right -= sc(124)
        parts["name"] = pygame.Rect(x, rect.y, max(sc(40), right - x), rect.h)
        return parts

    def draw_row(self, surface, item: Item, rect: pygame.Rect, t: float) -> None:
        sc = self.sc
        parts = self._row_parts(item, rect)
        dim = theme.TEXT_DIM
        if "check" in parts:
            box = parts["check"]
            on = item.key in self.selected
            pygame.draw.rect(surface, theme.ACCENT if on else theme.PANEL_HI, box, border_radius=sc(6))
            if on:
                draw_icon(surface, "check", box.inflate(sc(8), sc(8)), theme.BG)
        icon = {"root": "drive" if item.label == "USB" else "folder", "dir": "folder"}.get(item.kind, "note")
        colour = theme.ACCENT if item.kind in ("dir", "root") else theme.TEXT_DIM
        draw_icon(surface, icon, parts["icon"], colour)
        size = sc(17) if item.kind == "subsong" else sc(19)
        draw_marquee(surface, item.name, parts["name"], size, theme.TEXT, t=t)
        if "chip" in parts:
            c = parts["chip"]
            draw_chip(surface, item.label or "?", c.right, c.centery, sc(14), sc(8))
        if "expand" in parts:
            e = parts["expand"]
            pill = pygame.Rect(0, 0, e.w, sc(30))
            pill.center = e.center
            pygame.draw.rect(surface, theme.PANEL_HI, pill, border_radius=sc(15))
            img = theme.text(f"{item.subsong_count} {'▴' if item.expanded else '▾'}", sc(15), theme.TEXT)
            surface.blit(img, img.get_rect(center=pill.center))
        if "stars" in parts and item.rating:
            s = parts["stars"]
            draw_stars(surface, item.rating, s.x, s.centery, sc(7), sc(2), show_empty=False)
        if "duration" in parts:
            img = theme.text(fmt_time(item.duration), sc(14), dim)
            surface.blit(img, img.get_rect(midright=parts["duration"].midright))
        if "played" in parts:
            img = theme.text(fmt_played(item.last_played), sc(14), dim)
            surface.blit(img, img.get_rect(midright=parts["played"].midright))

    def tap_row(self, item: Item, x: int, index: int) -> None:
        row = self.list.row_rect(index)
        parts = self._row_parts(item, row)
        abs_x = row.x + x
        if "expand" in parts and parts["expand"].x <= abs_x <= parts["expand"].right:
            key = str(item.path)
            self.expanded.symmetric_difference_update({key})
            if key in self.expanded:
                # Index on demand so the subsongs are known.
                self.app.scanner.index_file(item.path)
            self.refresh(keep_offset=True)
            return
        if self.select_mode:
            if item.key in self.selected:
                del self.selected[item.key]
            else:
                self.selected[item.key] = item
            return
        if item.kind in ("dir", "root"):
            self.open_folder(item.path)
        elif item.kind == "file":
            if self.app.player.play_now(item.path):
                self.app.show_now_playing()
            else:
                self.app.toast(self.app.player.error or "Cannot play this file")
        elif item.kind == "subsong":
            if self.app.player.play_now(item.path, item.subsong):
                self.app.show_now_playing()

    def update(self, dt: float) -> None:
        super().update(dt)
        scanning = bool(self.app.background.status)
        if (scanning or self._was_scanning) and time.monotonic() - self._last_refresh > 2.0:
            self.refresh(keep_offset=True)  # pick up subsong counts as the scanner finds them
        self._was_scanning = scanning
        now = time.monotonic()
        if now - self._last_root_check < 2.0:
            return
        self._last_root_check = now
        if self.folder is None:
            if self.app.config.all_roots() != self._roots_seen:
                self.refresh(keep_offset=True)  # a USB drive came or went
        elif not self.folder.exists():
            self.open_folder(None)  # its drive was unplugged

    def draw(self, surface) -> None:
        self.draw_list(surface)
        if self.select_mode:
            title = f"{len(self.selected)} selected"
            left: list[Button] = []
            right = [
                Button("New list", self.new_playlist),
                Button("Add to list", self.add_to_playlist),
                Button("Play next", lambda: self.enqueue(True)),
                Button("Add to queue", lambda: self.enqueue(False)),
                Button("Cancel", self.exit_select),
            ]
        else:
            title = "Library" if self.folder is None else self.folder.name
            left = [Button("‹", self.go_up, enabled=self.folder is not None)]
            right = [
                Button("Home", lambda: self.open_folder(None)),
                Button(SORT_LABELS[self.sort], self.cycle_sort),
                Button("Lists", lambda: self.app.push(PlaylistsScreen(self.app))),
                Button("Random", self.toggle_random, active=self.app.player.shuffler is not None),
                Button("Select", self.enter_select),
            ]
        self.draw_header(surface, title, left, right)

    def empty_text(self) -> str:
        if self.folder is None:
            return "No music folders found. Put files in ~/Music or plug in a USB drive."
        return "No playable files in this folder"


# ---- now playing -------------------------------------------------------

class NowPlayingScreen(Screen):
    shows_mini_player = False

    def __init__(self, app: "App"):
        super().__init__(app)
        self.page = 0
        self._note_history: list[list[str]] = []
        self._last_note_push = 0.0
        self._stars_rect = pygame.Rect(0, 0, 0, 0)
        self._progress_rect = pygame.Rect(0, 0, 0, 0)
        self._song_id = None

    def lanes_per_page(self) -> int:
        return max(1, self.app.size[0] // self.sc(100))

    def press(self, pos) -> None:
        super().press(pos)
        if self._pressed_button is not None:
            return
        player = self.app.player
        if self._stars_rect.collidepoint(pos) and player.current:
            star = star_hit(self._stars_rect, pos[0])
            player.set_rating(None if player.rating() == star else star)
        elif self._progress_rect.inflate(0, self.sc(24)).collidepoint(pos) and player.current:
            duration = player.current.song.duration
            if duration:
                frac = (pos[0] - self._progress_rect.x) / max(1, self._progress_rect.w)
                player.seek(max(0.0, min(1.0, frac)) * duration)

    def draw(self, surface) -> None:
        sc = self.sc
        w, h = self.app.size
        player = self.app.player
        now = player.current
        title = now.song.title if now else "Nothing playing"
        right: list[Button] = []
        if now and now.song.subsong_count > 1:
            right += [
                Button("‹", lambda: player.select_subsong(now.subsong - 1), enabled=now.subsong > 0),
                Button(f"{now.subsong + 1}/{now.song.subsong_count}", lambda: None),
                Button("›", lambda: player.select_subsong(now.subsong + 1),
                       enabled=now.subsong + 1 < now.song.subsong_count),
            ]
        self.draw_header(surface, title, [Button("‹ Library", self.app.pop)], right)
        if now is None:
            img = theme.text("Pick something in the library", sc(20), theme.TEXT_DIM)
            surface.blit(img, img.get_rect(center=(w // 2, h // 2)))
            return
        if self._song_id != id(now):
            self._song_id = id(now)
            self.page = 0
            self._note_history = []

        # info strip: format chip, author, stars
        strip = pygame.Rect(0, self.header_h, w, sc(40))
        label = now.song.format or "?"
        chip_w = theme.text(label, sc(14), bold=True).get_width() + sc(16)
        draw_chip(surface, label, sc(8) + chip_w, strip.centery, sc(14), sc(8))
        x = sc(8) + chip_w + sc(12)
        info = now.song.author or now.path.name
        if player.mode == "shuffle":
            info = f"Random · {info}"
        stars_w = sc(5 * 32 + 4 * 6)
        draw_marquee(surface, info, pygame.Rect(x, strip.y, w - x - stars_w - sc(24), strip.h), sc(16),
                     theme.TEXT_DIM, t=time.monotonic())
        self._stars_rect = draw_stars(surface, player.rating(), w - stars_w - sc(12), strip.centery,
                                      sc(16), sc(6))

        snap = player.snapshot()
        footer_h = sc(116)
        scope = pygame.Rect(0, strip.bottom, w, sc(44))
        lanes = pygame.Rect(0, scope.bottom, w, h - footer_h - scope.bottom)
        self._draw_scope(surface, scope, snap)
        self._draw_lanes(surface, lanes, now, snap)
        self._draw_footer(surface, pygame.Rect(0, h - footer_h, w, footer_h), now, snap)

    def _draw_scope(self, surface, rect, snap) -> None:
        pygame.draw.rect(surface, theme.PANEL, rect)
        mid = rect.centery
        pygame.draw.line(surface, theme.PANEL_HI, (rect.x, mid), (rect.right, mid))
        if snap is None or snap.wave is None:
            return
        n = len(snap.wave)
        amp = rect.h * 0.45
        pts = [(rect.x + i * rect.w / (n - 1), mid - float(v) * amp * 1.6) for i, v in enumerate(snap.wave)]
        pygame.draw.lines(surface, theme.GOOD, False, pts, max(1, self.sc(2)))

    def _cell_text(self, cell: str, chars: int) -> str:
        if len(cell) <= chars:
            return cell
        parts = cell.split(" ")
        out = parts[0]
        for p in parts[1:]:
            if len(out) + 1 + len(p) > chars:
                break
            out += " " + p
        return out[:chars]

    def _draw_lanes(self, surface, rect, now, snap) -> None:
        sc = self.sc
        names = now.song.channel_names or ["Mix"]
        per_page = self.lanes_per_page()
        pages = max(1, (len(names) + per_page - 1) // per_page)
        self.page = min(self.page, pages - 1)
        first = self.page * per_page
        shown = list(range(first, min(len(names), first + per_page)))
        lane_w = rect.w // max(1, len(shown))
        row_h = sc(20)
        header_h = sc(22)
        levels = snap.levels if snap else []
        pattern = snap.pattern if snap else None
        notes_rows = None
        if pattern is None and snap and snap.notes is not None:
            nowt = time.monotonic()
            if nowt - self._last_note_push > 1 / 12:
                self._note_history.append(snap.notes)
                self._note_history = self._note_history[-64:]
                self._last_note_push = nowt
            notes_rows = self._note_history
        body = pygame.Rect(rect.x, rect.y + header_h, rect.w, rect.h - header_h)
        centre_y = body.centery - row_h // 2
        pygame.draw.rect(surface, theme.CURRENT_ROW, (rect.x, centre_y, rect.w, row_h))
        mono = sc(15)
        char_w = theme.text("0", mono, mono=True).get_width()
        for col, ch in enumerate(shown):
            lane = pygame.Rect(rect.x + col * lane_w, rect.y, lane_w, rect.h)
            level = levels[ch] if ch < len(levels) else (snap.master if snap and not levels else 0.0)
            bar_h = int(body.h * max(0.0, min(1.0, level)))
            if bar_h:
                bar = pygame.Rect(lane.x + sc(3), body.bottom - bar_h, lane.w - sc(6), bar_h)
                colour = theme.METER_HOT if level > 0.9 else theme.METER
                s = pygame.Surface(bar.size, pygame.SRCALPHA)
                s.fill((*colour, 70))
                surface.blit(s, bar.topleft)
            pygame.draw.line(surface, theme.PANEL_HI, (lane.right - 1, rect.y), (lane.right - 1, rect.bottom))
            label = theme.text(names[ch][:12], sc(13), theme.TEXT_DIM)
            surface.blit(label, label.get_rect(midtop=(lane.centerx, rect.y + sc(3))))
            chars = max(3, (lane.w - sc(8)) // max(1, char_w))
            prev = surface.get_clip()
            surface.set_clip(body.clip(lane))
            if pattern is not None:
                for i, row in enumerate(pattern.rows):
                    r = pattern.first_row + i
                    y = centre_y + (r - pattern.current_row) * row_h
                    if ch < len(row):
                        colour = theme.TEXT if r == pattern.current_row else theme.TEXT_DIM
                        img = theme.text(self._cell_text(row[ch], chars), mono, colour, mono=True)
                        surface.blit(img, img.get_rect(midtop=(lane.centerx, y + sc(1))))
            elif notes_rows:
                last = len(notes_rows) - 1
                for i, row in enumerate(notes_rows):
                    y = centre_y + (i - last) * row_h
                    if y < body.y - row_h:
                        continue
                    text_ = row[ch] if ch < len(row) else ""
                    if i > 0 and ch < len(notes_rows[i - 1]) and notes_rows[i - 1][ch] == text_:
                        text_ = "..."
                    colour = theme.TEXT if i == last else theme.TEXT_DIM
                    img = theme.text(text_, mono, colour, mono=True)
                    surface.blit(img, img.get_rect(midtop=(lane.centerx, y + sc(1))))
            surface.set_clip(prev)
        if pages > 1:
            img = theme.text(f"Channels {first + 1}–{shown[-1] + 1} of {len(names)}", sc(13), theme.TEXT_DIM)
            surface.blit(img, img.get_rect(bottomright=(rect.right - sc(8), rect.bottom - sc(4))))

    def _draw_footer(self, surface, rect, now, snap) -> None:
        sc = self.sc
        player = self.app.player
        pygame.draw.rect(surface, theme.PANEL, rect)
        pos = snap.position if snap else 0.0
        duration = now.song.duration
        bar = pygame.Rect(rect.x + sc(80), rect.y + sc(16), rect.w - sc(160), sc(8))
        self._progress_rect = bar
        pygame.draw.rect(surface, theme.PANEL_HI, bar, border_radius=sc(4))
        if duration:
            fill = bar.copy()
            fill.w = int(bar.w * max(0.0, min(1.0, pos / duration)))
            pygame.draw.rect(surface, theme.ACCENT, fill, border_radius=sc(4))
        a = theme.text(fmt_time(pos), sc(15), theme.TEXT_DIM)
        b = theme.text(fmt_time(duration), sc(15), theme.TEXT_DIM)
        surface.blit(a, a.get_rect(midright=(bar.x - sc(10), bar.centery)))
        surface.blit(b, b.get_rect(midleft=(bar.right + sc(10), bar.centery)))

        bh = sc(64)
        y = rect.bottom - bh - sc(12)
        transport = [
            Button("", player.previous, icon="prev"),
            Button("", player.toggle_pause, icon="play" if player.paused else "pause"),
            Button("", player.next, icon="next"),
        ]
        x = rect.centerx - (3 * sc(64) + 2 * sc(12)) // 2
        for btn in transport:
            btn.rect = pygame.Rect(x, y, sc(64), bh)
            x += sc(76)
        extra = [Button("Queue", lambda: self.app.push(QueueScreen(self.app)))]
        if player.shuffler:
            extra.insert(0, Button("Random off", player.stop_shuffle, active=True))
        layout_row(extra, rect.right - sc(8), y, bh, sc(8), sc)
        names = now.song.channel_names or []
        pages = max(1, (len(names) + self.lanes_per_page() - 1) // self.lanes_per_page())
        paging = []
        if pages > 1:
            paging = [Button("Channels", lambda: setattr(self, "page", (self.page + 1) % pages))]
            paging[0].rect = pygame.Rect(rect.x + sc(8), y, paging[0].width_for(sc), bh)
        for btn in transport + extra + paging:
            btn.draw(surface, sc)
        self.buttons += transport + extra + paging


# ---- playlists and queue -------------------------------------------------

class PlaylistsScreen(ListScreen):
    def on_show(self) -> None:
        self.list.set_items(self.app.db.playlists(), keep_offset=True)

    def draw_row(self, surface, item, rect, t) -> None:
        sc = self.sc
        draw_icon(surface, "note", pygame.Rect(rect.x + sc(10), rect.y, sc(40), rect.h), theme.ACCENT)
        draw_marquee(surface, item.name, pygame.Rect(rect.x + sc(56), rect.y, rect.w - sc(200), rect.h),
                     sc(19), t=t)
        img = theme.text(f"{item.count} tracks", sc(15), theme.TEXT_DIM)
        surface.blit(img, img.get_rect(midright=(rect.right - sc(12), rect.centery)))

    def tap_row(self, item, x, index) -> None:
        self.app.push(PlaylistScreen(self.app, item))

    def draw(self, surface) -> None:
        self.draw_list(surface)
        self.draw_header(surface, "Playlists", [Button("‹", self.app.pop)], [])

    def empty_text(self) -> str:
        return "No playlists yet. Use Select in the library to make one."


class SubsongListScreen(ListScreen):
    """Rows that each describe one subsong id."""

    def describe(self, subsong_id: int) -> dict:
        d = self.app.db.describe(subsong_id)
        return d or {"title": "(missing)", "format": "", "rating": None, "path": None}

    def draw_subsong_row(self, surface, info: dict, rect, t, marker: str = "", dim: bool = False) -> None:
        sc = self.sc
        colour = theme.TEXT_DIM if dim or info["path"] is None else theme.TEXT
        x = rect.x + sc(12)
        if marker:
            img = theme.text(marker, sc(18), theme.ACCENT, bold=True)
            surface.blit(img, img.get_rect(midleft=(x, rect.centery)))
        x += sc(28)
        right = draw_chip(surface, info["format"] or "?", rect.right - sc(8), rect.centery, sc(14), sc(8))
        if info["rating"]:
            draw_stars(surface, info["rating"], right - sc(86), rect.centery, sc(7), sc(2), show_empty=False)
            right -= sc(90)
        draw_marquee(surface, info["title"], pygame.Rect(x, rect.y, right - x - sc(8), rect.h), sc(18),
                     colour, t=t)


class PlaylistScreen(SubsongListScreen):
    def __init__(self, app, playlist):
        super().__init__(app)
        self.playlist = playlist
        self._confirm_delete = 0.0

    def on_show(self) -> None:
        ids = self.app.db.playlist_items(self.playlist.id)
        self.list.set_items([(sid, self.describe(sid)) for sid in ids], keep_offset=True)

    def draw_row(self, surface, item, rect, t) -> None:
        self.draw_subsong_row(surface, item[1], rect, t)

    def tap_row(self, item, x, index) -> None:
        ids = [sid for sid, _ in self.list.items[index:]]
        self._play(ids)

    def _play(self, ids: list[int]) -> None:
        player = self.app.player
        if not ids:
            return
        player.stop_shuffle()
        player.enqueue(ids, next_up=True)
        if player.play_queue_index(self.app.db.queue_position() + 1):
            self.app.show_now_playing()
        else:
            self.app.toast("These files are not available right now")

    def delete(self) -> None:
        if time.monotonic() - self._confirm_delete < 3:
            self.app.db.delete_playlist(self.playlist.id)
            self.app.toast(f"Deleted {self.playlist.name}")
            self.app.pop()
        else:
            self._confirm_delete = time.monotonic()
            self.app.toast("Tap Delete again to confirm")

    def draw(self, surface) -> None:
        self.draw_list(surface)
        ids = [sid for sid, _ in self.list.items]
        self.draw_header(surface, self.playlist.name, [Button("‹", self.app.pop)], [
            Button("Play", lambda: self._play(ids)),
            Button("Add to queue", lambda: (self.app.player.enqueue(ids, next_up=False),
                                            self.app.toast(f"{len(ids)} added to the queue"))),
            Button("Delete", self.delete, active=time.monotonic() - self._confirm_delete < 3),
        ])

    def empty_text(self) -> str:
        return "This playlist is empty"


class QueueScreen(SubsongListScreen):
    def __init__(self, app):
        super().__init__(app)
        self._confirm_clear = 0.0
        self._position = -1

    def on_show(self) -> None:
        ids = self.app.db.queue()
        self.list.set_items([(i, sid, self.describe(sid)) for i, sid in enumerate(ids)])
        pos = self.app.db.queue_position()
        if pos >= 0:
            self.list.rect = self.content_rect()
            self.list.scroll_to(pos)

    def draw_row(self, surface, item, rect, t) -> None:
        index, _, info = item
        marker = "▶" if index == self._position else ""
        self.draw_subsong_row(surface, info, rect, t, marker=marker, dim=index < self._position)

    def tap_row(self, item, x, index) -> None:
        self.app.player.stop_shuffle()
        if self.app.player.play_queue_index(index):
            self.app.show_now_playing()

    def clear(self) -> None:
        if time.monotonic() - self._confirm_clear < 3:
            self.app.player.clear_queue()
            self.on_show()
        else:
            self._confirm_clear = time.monotonic()
            self.app.toast("Tap Clear again to confirm")

    def draw(self, surface) -> None:
        self._position = self.app.db.queue_position()
        self.draw_list(surface)
        self.draw_header(surface, "Queue", [Button("‹", self.app.pop)], [
            Button("Clear", self.clear, active=time.monotonic() - self._confirm_clear < 3),
        ])

    def empty_text(self) -> str:
        return "The queue is empty. Use Select in the library to add tracks."


class PickPlaylistScreen(ListScreen):
    def __init__(self, app, on_pick: Callable):
        super().__init__(app)
        self.on_pick = on_pick

    def on_show(self) -> None:
        self.list.set_items(self.app.db.playlists())

    def draw_row(self, surface, item, rect, t) -> None:
        PlaylistsScreen.draw_row(self, surface, item, rect, t)

    def tap_row(self, item, x, index) -> None:
        self.app.pop()
        self.on_pick(item)

    def draw(self, surface) -> None:
        self.draw_list(surface)
        self.draw_header(surface, "Add to which playlist?", [Button("‹", self.app.pop)], [])

    def empty_text(self) -> str:
        return "No playlists yet. Use New list instead."
