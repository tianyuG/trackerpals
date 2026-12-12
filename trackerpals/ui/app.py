"""The full-screen app: window, input, the screen stack and the mini player bar."""

from __future__ import annotations

import logging
import os
import time

import pygame

from ..audio import SoundDeviceOutput
from ..config import Config
from ..engines import Registry
from ..library import BackgroundScanner, Database, Scanner
from ..player import Player
from . import theme
from .screens import BrowserScreen, NowPlayingScreen, Screen
from .widgets import Button, draw_chip, draw_marquee, hit_button

log = logging.getLogger(__name__)


class App:
    def __init__(self, config: Config, output_cls=SoundDeviceOutput, background_scan: bool = True):
        self.config = config
        os.environ.setdefault("SDL_VIDEO_KMSDRM_LEGACY", "0")
        pygame.display.init()  # not pygame.init(): SDL must not grab the sound card
        pygame.font.init()
        pygame.display.set_caption("trackerpals")
        self.rotate = config.rotate % 360
        if config.fullscreen:
            self.display = pygame.display.set_mode((0, 0), pygame.FULLSCREEN)
            pygame.mouse.set_visible(False)
        else:
            w, h = config.window_size
            self.display = pygame.display.set_mode((h, w) if self.rotate in (90, 270) else (w, h))
        pw, ph = self.display.get_size()
        if self.rotate:
            # Draw landscape off-screen and turn it onto a portrait panel (e.g. the HyperPixel,
            # whose native mode is 480x800); SDL's KMS backend can't rotate by itself.
            self.size = (ph, pw) if self.rotate in (90, 270) else (pw, ph)
            self.surface = pygame.Surface(self.size)
        else:
            self.surface = self.display
            self.size = (pw, ph)
        self.sc = theme.Scale(self.size[1])
        self.mini_bar_h = self.sc(64)

        self.registry = Registry.default(config.sample_rate, config.default_song_seconds,
                                         config.sid_rom_dir, config.songlengths)
        self.db = Database(config.db_path)
        self.scanner = Scanner(self.db, self.registry)
        self.player = Player(self.registry, self.db, self.scanner, config.sample_rate,
                             config.play_count_seconds, config.visual_delay_ms / 1000.0,
                             output_cls=output_cls, device=config.audio_device)
        self.background = BackgroundScanner(self.scanner, config.all_roots)
        if background_scan:
            self.background.start()

        self.stack: list[Screen] = [BrowserScreen(self)]
        self._toast: tuple[str, float] | None = None
        self._mini_buttons: list[Button] = []
        self._press_target = None  # "mini", "mini-button" or the screen
        self._mini_pressed: Button | None = None
        self.running = True
        if self.player.error:
            self.toast(self.player.error)

    # ---- navigation ------------------------------------------------

    @property
    def top(self) -> Screen:
        return self.stack[-1]

    def push(self, screen: Screen) -> None:
        self.stack.append(screen)
        screen.on_show()

    def pop(self) -> None:
        if len(self.stack) > 1:
            self.stack.pop()
            self.top.on_show()

    def show_now_playing(self) -> None:
        if not isinstance(self.top, NowPlayingScreen):
            self.push(NowPlayingScreen(self))

    def toast(self, message: str, seconds: float = 2.5) -> None:
        self._toast = (message, time.monotonic() + seconds)

    # ---- input -----------------------------------------------------

    def _mini_rect(self) -> pygame.Rect | None:
        if not self.top.shows_mini_player or self.player.current is None:
            return None
        w, h = self.size
        return pygame.Rect(0, h - self.mini_bar_h, w, self.mini_bar_h)

    def to_logical(self, pos) -> tuple[int, int]:
        """Map a touch on the physical panel to the (possibly rotated) drawing surface."""
        x, y = pos
        w, h = self.size
        if self.rotate == 90:
            return y, h - 1 - x
        if self.rotate == 180:
            return w - 1 - x, h - 1 - y
        if self.rotate == 270:
            return w - 1 - y, x
        return x, y

    def present(self) -> None:
        if self.rotate:
            self.display.blit(pygame.transform.rotate(self.surface, -self.rotate), (0, 0))
        pygame.display.flip()

    def handle_event(self, event: pygame.event.Event) -> None:
        if self.rotate and hasattr(event, "pos"):
            event = pygame.event.Event(event.type, {**event.dict, "pos": self.to_logical(event.pos)})
        if event.type == pygame.QUIT:
            self.running = False
        elif event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
            mini = self._mini_rect()
            if mini and mini.collidepoint(event.pos):
                self._press_target = "mini"
                self._mini_pressed = hit_button(self._mini_buttons, event.pos)
            else:
                self._press_target = self.top
                self.top.press(event.pos)
        elif event.type == pygame.MOUSEMOTION and event.buttons and event.buttons[0]:
            if self._press_target is self.top:
                self.top.move(event.pos)
        elif event.type == pygame.MOUSEBUTTONUP and event.button == 1:
            target, self._press_target = self._press_target, None
            if target == "mini":
                mini = self._mini_rect()
                if self._mini_pressed and self._mini_pressed.rect.collidepoint(event.pos):
                    self._mini_pressed.action()
                elif mini and mini.collidepoint(event.pos):
                    self.show_now_playing()
                self._mini_pressed = None
            elif target is self.top:
                self.top.release(event.pos)
        elif event.type == pygame.KEYDOWN:
            if event.key in (pygame.K_ESCAPE, pygame.K_BACKSPACE):
                self.pop()
            elif event.key == pygame.K_SPACE:
                self.player.toggle_pause()
            elif event.key == pygame.K_q and not self.config.fullscreen:
                self.running = False

    # ---- drawing ---------------------------------------------------

    def _draw_mini(self, surface: pygame.Surface) -> None:
        rect = self._mini_rect()
        self._mini_buttons = []
        if rect is None:
            return
        sc = self.sc
        now = self.player.current
        pygame.draw.rect(surface, theme.PANEL, rect)
        pygame.draw.line(surface, theme.ACCENT, rect.topleft, rect.topright, sc(2))
        pos = self.player.position()
        if now.song.duration:
            frac = max(0.0, min(1.0, pos / now.song.duration))
            pygame.draw.line(surface, theme.ACCENT, rect.topleft, (rect.x + int(rect.w * frac), rect.y), sc(4))
        bw = sc(64)
        buttons = [
            Button("", self.player.toggle_pause, icon="play" if self.player.paused else "pause"),
            Button("", self.player.next, icon="next"),
        ]
        x = rect.right - sc(8)
        for b in reversed(buttons):
            x -= bw
            b.rect = pygame.Rect(x, rect.y + sc(6), bw, rect.h - sc(12))
            b.draw(surface, sc)
            x -= sc(8)
        self._mini_buttons = buttons
        label = now.song.format or "?"
        chip_left = draw_chip(surface, label, x - sc(4), rect.centery, sc(14), sc(8))
        prefix = "Random · " if self.player.shuffler else ""
        draw_marquee(surface, prefix + now.song.title, pygame.Rect(sc(16), rect.y, chip_left - sc(28), rect.h),
                     sc(18), t=time.monotonic())

    def _draw_toast(self, surface: pygame.Surface) -> None:
        if not self._toast:
            return
        message, until = self._toast
        if time.monotonic() > until:
            self._toast = None
            return
        sc = self.sc
        img = theme.text(message, sc(17), theme.TEXT)
        box = img.get_rect().inflate(sc(32), sc(20))
        box.midbottom = (self.size[0] // 2, self.size[1] - self.mini_bar_h - sc(12))
        pygame.draw.rect(surface, theme.PANEL_HI, box, border_radius=sc(12))
        surface.blit(img, img.get_rect(center=box.center))

    def frame(self, dt: float) -> None:
        self.player.update()
        if self.player.error and self._toast is None and self.player.current is None:
            self.toast(self.player.error)
            self.player.error = None
        screen = self.top
        screen.update(dt)
        self.surface.fill(theme.BG)
        screen.draw(self.surface)
        self._draw_mini(self.surface)
        if isinstance(screen, BrowserScreen) and self.background.status and not self._toast:
            img = theme.text(self.background.status, self.sc(13), theme.TEXT_DIM)
            self.surface.blit(img, img.get_rect(bottomleft=(self.sc(8), screen.content_rect().bottom - self.sc(4))))
        self._draw_toast(self.surface)

    def run(self) -> None:
        clock = pygame.time.Clock()
        try:
            while self.running:
                dt = clock.tick(60) / 1000.0
                for event in pygame.event.get():
                    self.handle_event(event)
                self.frame(dt)
                self.present()
        finally:
            self.close()

    def close(self) -> None:
        self.background.stop()
        self.player.close()
        theme.reset_caches()
        pygame.quit()
