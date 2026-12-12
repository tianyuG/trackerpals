"""Command line entry point.

    python -m trackerpals                 # the touch-screen app
    python -m trackerpals --window        # in a window, for development
    python -m trackerpals play FILE...    # play files in the terminal (bring-up test)
    python -m trackerpals scan            # index the library and exit
    python -m trackerpals formats         # list the file types each engine plays
"""

from __future__ import annotations

import argparse
import logging
import sys
import time
from pathlib import Path

from .config import Config


def cmd_play(args, config: Config) -> int:
    from .engines import EngineError, Registry

    registry = Registry.default(config.sample_rate, config.default_song_seconds,
                                config.sid_rom_dir, config.songlengths)
    from .audio import SoundDeviceOutput

    for name in args.files:
        path = Path(name)
        try:
            song = registry.open(path, args.subsong)
        except EngineError as exc:
            print(f"{path.name}: {exc}", file=sys.stderr)
            continue
        print(f"{song.format} | {song.title} | {song.author or 'unknown'} | "
              f"subsong {song.subsong + 1}/{song.subsong_count} | {len(song.channel_names)} channels")
        done = False

        def fill(frames):
            nonlocal done
            import numpy as np
            block = song.render(frames)
            out = np.zeros((frames, 2), dtype=np.int16)
            out[: len(block)] = block
            if len(block) < frames:
                done = True
            return out

        out = SoundDeviceOutput(config.sample_rate, fill, device=config.audio_device)
        out.start()
        limit = args.seconds or (song.duration or config.default_song_seconds)
        start = time.monotonic()
        try:
            while not done and time.monotonic() - start < limit:
                print(f"\r  {song.position():6.1f}s / {song.duration or 0:6.1f}s", end="", flush=True)
                time.sleep(0.25)
        except KeyboardInterrupt:
            pass
        finally:
            out.close()
            song.close()
            print()
    return 0


def cmd_scan(args, config: Config) -> int:
    from .engines import Registry
    from .library import Database, Scanner

    registry = Registry.default(config.sample_rate, config.default_song_seconds,
                                config.sid_rom_dir, config.songlengths)
    scanner = Scanner(Database(config.db_path), registry)
    for root in config.all_roots():
        n = scanner.scan(root, progress=lambda c: print(f"\r{root}: {c}", end="", flush=True))
        print(f"\r{root}: {n} files")
    return 0


def cmd_formats(args, config: Config) -> int:
    from .engines import Registry

    registry = Registry.default(config.sample_rate)
    for engine in registry.engines:
        exts = sorted(engine.extensions())
        status = ", ".join(exts) if exts else "NOT AVAILABLE (library missing)"
        print(f"{engine.name}: {status}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="trackerpals")
    parser.add_argument("--config", type=Path, help="config file (default ~/.config/trackerpals/config.toml)")
    parser.add_argument("--window", action="store_true", help="run in a window instead of full screen")
    parser.add_argument("--size", default=None, help="window size, e.g. 800x480")
    parser.add_argument("--no-audio", action="store_true", help="run without a sound device")
    parser.add_argument("-v", "--verbose", action="store_true")
    sub = parser.add_subparsers(dest="command")
    play = sub.add_parser("play", help="play files in the terminal")
    play.add_argument("files", nargs="+")
    play.add_argument("--subsong", type=int, default=None, help="0-based subsong")
    play.add_argument("--seconds", type=float, default=None, help="stop after this long")
    sub.add_parser("scan", help="index the library and exit")
    sub.add_parser("formats", help="list supported file types")
    args = parser.parse_args(argv)

    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(levelname)s %(name)s: %(message)s")
    config = Config.load(args.config)
    if args.window:
        config.fullscreen = False
    if args.size:
        w, h = args.size.lower().split("x")
        config.window_size = (int(w), int(h))

    if args.command == "play":
        return cmd_play(args, config)
    if args.command == "scan":
        return cmd_scan(args, config)
    if args.command == "formats":
        return cmd_formats(args, config)

    from .audio import NullOutput, SoundDeviceOutput
    from .ui.app import App

    App(config, output_cls=NullOutput if args.no_audio else SoundDeviceOutput).run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
