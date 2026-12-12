"""Drives the real UI on SDL's dummy video driver: no screen needed."""

import os

os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
os.environ.setdefault("SDL_AUDIODRIVER", "dummy")

import pygame  # noqa: E402
import pytest  # noqa: E402

from trackerpals.audio import NullOutput  # noqa: E402
from trackerpals.config import Config  # noqa: E402
from trackerpals.ui.app import App  # noqa: E402
from trackerpals.ui.browser_model import list_folder  # noqa: E402
from trackerpals.ui.screens import BrowserScreen, NowPlayingScreen, PlaylistsScreen, QueueScreen  # noqa: E402
from trackerpals.ui.widgets import marquee_offset  # noqa: E402


@pytest.fixture(params=[(800, 480), (1280, 720)], ids=["hyperpixel", "dsi-720p"])
def app(request, library, tmp_path):
    cfg = Config(roots=[library], usb_mount_dirs=[], db_path=tmp_path / "ui.db",
                 fullscreen=False, window_size=request.param)
    a = App(cfg, output_cls=NullOutput, background_scan=False)
    a.scanner.scan(library)
    a.top.refresh()
    yield a
    a.close()


def tap(app, pos):
    app.handle_event(pygame.event.Event(pygame.MOUSEBUTTONDOWN, pos=pos, button=1))
    app.handle_event(pygame.event.Event(pygame.MOUSEBUTTONUP, pos=pos, button=1))


def frames(app, n=1):
    for _ in range(n):
        app.player.output.pump(1024)
        app.frame(1 / 60)


def row_centre(screen, index):
    return screen.list.row_rect(index).center


def test_browse_and_play(app, library):
    browser = app.top
    frames(app)
    assert [i.kind for i in browser.list.items] == ["root"]
    tap(app, row_centre(browser, 0))
    assert browser.folder == library
    assert [i.name for i in browser.list.items] == ["Amiga", "C64", "game.nsf"]  # folders first
    tap(app, row_centre(browser, 0))
    frames(app)
    tap(app, row_centre(browser, 1))
    assert isinstance(app.top, NowPlayingScreen)
    frames(app, 20)
    assert app.player.current.path.name == "second.mod"
    app.pop()
    frames(app)
    browser.go_up()
    assert browser.folder == library


def test_expand_subsongs_and_play_one(app, library):
    browser = app.top
    browser.open_folder(library / "C64")
    frames(app)
    item = browser.list.items[0]
    assert item.subsong_count == 2
    expand = browser._row_parts(item, browser.list.row_rect(0))["expand"]
    tap(app, expand.center)
    frames(app)
    assert [i.kind for i in browser.list.items] == ["file", "subsong", "subsong"]
    tap(app, row_centre(browser, 2))
    assert app.player.current.subsong == 1


def test_rate_from_now_playing(app, library):
    app.player.play_now(library / "game.nsf")
    app.show_now_playing()
    frames(app, 5)
    np_screen = app.top
    stars = np_screen._stars_rect
    tap(app, (stars.x + stars.w * 0.7, stars.centery))
    assert app.player.rating() == 4
    tap(app, (stars.x + stars.w * 0.7, stars.centery))  # same star again clears it
    assert app.player.rating() is None


def test_select_queue_and_playlist(app, library):
    browser = app.top
    browser.open_folder(library / "Amiga")
    browser.enter_select()
    frames(app)
    tap(app, row_centre(browser, 0))
    tap(app, row_centre(browser, 1))
    assert len(browser.selected) == 2
    browser.enqueue(next_up=False)
    assert len(app.db.queue()) == 2 and not browser.select_mode
    browser.enter_select()
    tap(app, row_centre(browser, 0))
    browser.new_playlist()
    assert app.db.playlists()[0].count == 1
    app.push(PlaylistsScreen(app))
    frames(app)
    app.push(QueueScreen(app))
    frames(app)


def test_random_needs_folder_and_toggles(app, library):
    browser = app.top
    browser.toggle_random()
    assert app.player.shuffler is None
    browser.open_folder(library)
    browser.toggle_random()
    assert app.player.shuffler is not None and isinstance(app.top, NowPlayingScreen)
    frames(app, 3)
    app.pop()
    browser.toggle_random()
    assert app.player.shuffler is None


def test_sort_modes(app, library, registry):
    folder = library / "Amiga"
    sid_first = app.db.subsong_id(folder / "first.mod", 0)
    app.db.record_play(sid_first, at=5000.0)
    names = lambda sort: [i.name for i in list_folder(folder, registry, app.db, sort)]  # noqa: E731
    assert names("az") == ["first.mod", "second.mod"]
    assert names("za") == ["second.mod", "first.mod"]
    assert names("recent") == ["first.mod", "second.mod"]
    assert names("least") == ["second.mod", "first.mod"]
    browser = app.top
    browser.open_folder(folder)
    for _ in range(4):
        browser.cycle_sort()
        frames(app)
    assert isinstance(browser, BrowserScreen) and browser.sort == "az"


def test_marquee_offset():
    assert marquee_offset(0, 10.0) == 0
    assert marquee_offset(100, 0.5) == 0          # pause at start
    assert 0 < marquee_offset(100, 2.0) < 100    # scrolling
    assert marquee_offset(100, 1.5 + 2.5 + 0.5) == 100  # pause at end


def test_rotated_panel_maps_touches(library, tmp_path):
    cfg = Config(roots=[library], usb_mount_dirs=[], db_path=tmp_path / "r.db",
                 fullscreen=False, window_size=(800, 480), rotate=90)
    a = App(cfg, output_cls=NullOutput, background_scan=False)
    try:
        assert a.display.get_size() == (480, 800)
        assert a.size == (800, 480)
        # top-left of the landscape picture sits at the top-right of the portrait panel
        assert a.to_logical((479, 0)) == (0, 0)
        assert a.to_logical((0, 799)) == (799, 479)
        frames(a)
        a.present()
        browser = a.top
        lx, ly = row_centre(browser, 0)
        tap(a, (480 - 1 - ly, lx))  # physical position of the first row
        assert browser.folder == library
    finally:
        a.close()
