import random
import shutil

import pytest

from trackerpals.library import Shuffler, collect_entries


def test_scan_indexes_playable_files(library, scanner, db):
    assert scanner.scan(library) == 4
    stats = db.folder_stats(library / "Amiga")
    assert set(stats) == {str(library / "Amiga" / "first.mod"), str(library / "Amiga" / "second.mod")}
    rows = db.subsongs_for_path(library / "C64" / "tune.sid")
    assert [r.subsong for r in rows] == [0, 1]


def test_ratings_survive_moves(library, scanner, db):
    scanner.scan(library)
    sid = library / "C64" / "tune.sid"
    sub_id = db.subsong_id(sid, 1)
    db.set_rating(sub_id, 4)
    moved = library / "Amiga" / "renamed.sid"
    shutil.move(sid, moved)
    scanner.scan(library)
    assert db.subsong_id(sid, 1) is None
    assert db.subsong_id(moved, 1) == sub_id
    assert db.subsong(sub_id).rating == 4


def test_rating_can_be_cleared_and_is_validated(library, scanner, db):
    scanner.scan(library)
    sub_id = db.subsong_id(library / "game.nsf", 0)
    db.set_rating(sub_id, 5)
    db.set_rating(sub_id, None)
    assert db.subsong(sub_id).rating is None
    with pytest.raises(ValueError):
        db.set_rating(sub_id, 6)


def test_only_last_ten_plays_kept(library, scanner, db):
    scanner.scan(library)
    sub_id = db.subsong_id(library / "game.nsf", 2)
    for t in range(15):
        db.record_play(sub_id, at=1000.0 + t)
    plays = db.last_plays(sub_id)
    assert plays == [1000.0 + t for t in range(14, 4, -1)]
    assert db.subsong(sub_id).last_played == 1014.0


def test_playlists(library, scanner, db):
    scanner.scan(library)
    a = db.subsong_id(library / "game.nsf", 0)
    b = db.subsong_id(library / "C64" / "tune.sid", 1)
    pid = db.create_playlist(db.next_playlist_name())
    db.add_to_playlist(pid, [a, b])
    db.add_to_playlist(pid, [a])
    assert db.playlist_items(pid) == [a, b, a]
    assert db.playlists()[0].name == "Playlist 1"
    assert db.next_playlist_name() == "Playlist 2"
    db.delete_playlist(pid)
    assert db.playlists() == []


def test_shuffle_no_repeats_until_all_played(library, scanner, db, registry):
    scanner.scan(library)
    entries = collect_entries(library, registry, db)
    # 2 MODs + 2 SID subsongs + 3 NSF subsongs, each subsong its own entry
    assert len(entries) == 7
    shuffler = Shuffler(db, library, entries, random.Random(1))
    first_round = [shuffler.next() for _ in range(7)]
    assert sorted(first_round) == sorted(entries)
    second = shuffler.next()
    assert second != first_round[-1]


def test_shuffle_progress_survives_restart(library, scanner, db, registry):
    scanner.scan(library)
    entries = collect_entries(library, registry, db)
    played = [Shuffler(db, library, entries, random.Random(2)).next() for _ in range(3)]
    rest = Shuffler(db, library, entries, random.Random(3))
    remaining = [rest.next() for _ in range(4)]
    assert sorted(played + remaining) == sorted(entries)


def test_shuffle_subfolder_scope(library, scanner, db, registry):
    scanner.scan(library)
    entries = collect_entries(library / "Amiga", registry, db)
    assert {e[0] for e in entries} == {str(library / "Amiga" / "first.mod"),
                                      str(library / "Amiga" / "second.mod")}
