import numpy as np
import pytest

import fixtures
from trackerpals.engines import EngineError


@pytest.mark.parametrize("maker,fmt,channels,subsongs", [
    (fixtures.make_mod, "MOD", 4, 1),
    (fixtures.make_sid, "SID", 3, 2),
    (fixtures.make_nsf, "NSF", 5, 3),
])
def test_probe_and_render(tmp_path, registry, maker, fmt, channels, subsongs):
    path = maker(tmp_path / f"x.{fmt.lower()}")
    probe = registry.probe(path)
    assert probe.format == fmt
    assert probe.channels == channels
    assert len(probe.subsongs) == subsongs

    with registry.open(path) as song:
        block = song.render(4800)
        assert block.shape == (4800, 2)
        assert block.dtype == np.int16
        assert np.abs(block).max() > 1000, "expected an audible tone"
        assert song.position() == pytest.approx(0.1, abs=0.02)
        assert len(song.channel_names) == channels
        song.seek(2.0)
        assert song.position() == pytest.approx(2.0, abs=0.1)


def test_mod_pattern_view_and_end(tmp_path, registry):
    path = fixtures.make_mod(tmp_path / "x.mod")
    with registry.open(path) as song:
        assert song.duration == pytest.approx(7.68, abs=0.01)
        song.render(48000)
        window = song.pattern_window(4, 4)
        assert window is not None and window.rows
        assert len(window.rows[0]) == 4
        levels = song.channel_levels()
        assert levels[0] > 0 and levels[3] == 0
        song.seek(7.6)
        assert len(song.render(48000)) < 48000  # ended


def test_sid_subsong_and_notes(tmp_path, registry):
    path = fixtures.make_sid(tmp_path / "x.sid", songs=3)
    with registry.open(path, subsong=2) as song:
        assert song.subsong == 2 and song.subsong_count == 3
        song.render(4800)
        notes = song.channel_notes()
        assert notes[0] != "---" and notes[1] == "---"


def test_unknown_extension(tmp_path, registry):
    path = tmp_path / "notes.txt"
    path.write_text("hello")
    assert not registry.is_playable(path)
    with pytest.raises(EngineError):
        registry.open(path)


def test_amiga_prefix_names(tmp_path, registry):
    path = fixtures.make_mod(tmp_path / "mod.amigatune")
    assert registry.is_playable(path)
    assert registry.label_for(path) == "MOD"


def test_display_name_hides_format(registry):
    assert registry.display_name("/m/space tune.mod") == "space tune"
    assert registry.display_name("/m/song.v2.xm") == "song.v2"
    assert registry.display_name("/m/mod.amigatune") == "amigatune"
    assert registry.display_name("/m/readme.txt") == "readme.txt"
    assert registry.display_name("/m/.mod") == ".mod"
