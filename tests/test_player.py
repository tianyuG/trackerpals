import pytest

from trackerpals.audio import NullOutput
from trackerpals.player import Player


@pytest.fixture
def player(registry, db, scanner):
    p = Player(registry, db, scanner, play_count_seconds=1.0, output_cls=NullOutput)
    yield p
    p.close()


def pump(player, seconds):
    for _ in range(int(seconds * 48000 / 1024) + 1):
        player.output.pump(1024)
        player.update()


def test_play_now_counts_play_after_threshold(player, library, db):
    path = library / "game.nsf"
    assert player.play_now(path)
    sub_id = player.current.subsong_id
    pump(player, 0.5)
    assert db.last_plays(sub_id) == []
    pump(player, 0.7)
    assert len(db.last_plays(sub_id)) == 1
    snap = player.snapshot()
    assert snap is not None and snap.master > 0


def test_queue_play_next_and_append(player, library, db, scanner):
    scanner.scan(library)
    player.play_now(library / "Amiga" / "first.mod")
    player.enqueue_paths([(library / "game.nsf", 1)], next_up=False)
    player.enqueue_paths([(library / "Amiga" / "second.mod", None)], next_up=True)
    queue = db.queue()
    assert len(queue) == 3
    assert db.queue_position() == 0
    assert player.next()
    assert player.current.path.name == "second.mod"
    assert player.next()
    assert player.current.path.name == "game.nsf" and player.current.subsong == 1
    assert not player.next()  # end of queue
    assert player.current is None
    # the queue persists; played entries stay
    assert db.queue() == queue


def test_track_end_advances(player, library, db, scanner):
    player.play_now(library / "Amiga" / "first.mod")
    player.enqueue_paths([(library / "Amiga" / "second.mod", None)], next_up=False)
    player.seek(7.5)
    pump(player, 0.5)
    assert player.current.path.name == "second.mod"


def test_shuffle_mode(player, library, db):
    assert player.start_shuffle(library / "Amiga")
    first = player.current.path.name
    player.next()
    assert player.current.path.name != first
    assert db.queue() == []  # random play does not touch the queue
    player.stop_shuffle()
    assert player.mode == "queue"


def test_rating_and_subsong(player, library, db):
    player.play_now(library / "C64" / "tune.sid")
    player.set_rating(3)
    assert player.rating() == 3
    assert player.select_subsong(1)
    assert player.rating() is None
    assert player.current.subsong == 1
    assert db.subsong(db.queue()[db.queue_position()]).subsong == 1


def test_missing_file_is_skipped(player, library, db, scanner):
    scanner.scan(library)
    player.enqueue_paths([(library / "Amiga" / "first.mod", None),
                          (library / "game.nsf", 0)], next_up=False)
    (library / "Amiga" / "first.mod").unlink()
    assert player.play_queue_index(0)
    assert player.current.path.name == "game.nsf"
