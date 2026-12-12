"""Tiny, hand-built music files so the engine tests need no downloaded content.

Each builder writes a valid file that makes an audible tone, so the tests can
check that real audio comes out of each library.
"""

from __future__ import annotations

import struct
from pathlib import Path


def _pad(text: str, size: int) -> bytes:
    return text.encode("latin-1")[:size].ljust(size, b"\0")


def make_mod(path: Path, title: str = "fixture mod") -> Path:
    """4-channel ProTracker module: one square-wave sample, one 64-row pattern."""
    sample = bytes([0x40] * 16 + [0xC0] * 16)  # signed 8-bit square wave
    header = _pad(title, 20)
    samples = b""
    for i in range(31):
        if i == 0:
            samples += _pad("square", 22)
            samples += struct.pack(">HBBHH", len(sample) // 2, 0, 64, 0, len(sample) // 2)
        else:
            samples += _pad("", 22) + struct.pack(">HBBHH", 0, 0, 0, 0, 1)
    order = bytes([0] * 128)
    song = bytes([1, 127]) + order + b"M.K."

    def cell(period: int, sample_no: int, effect: int = 0, param: int = 0) -> bytes:
        return bytes([
            (sample_no & 0xF0) | ((period >> 8) & 0x0F),
            period & 0xFF,
            ((sample_no & 0x0F) << 4) | (effect & 0x0F),
            param,
        ])

    rows = []
    for row in range(64):
        cells = [b"\0\0\0\0"] * 4
        if row == 0:
            cells[0] = cell(428, 1)
        if row == 16:
            cells[1] = cell(214, 1)
        if row == 32:
            cells[2] = cell(320, 1)
        rows.append(b"".join(cells))
    pattern = b"".join(rows)
    path.write_bytes(header + samples + song + pattern + sample)
    return path


def _sid_init_code() -> bytes:
    # LDA #$0F STA $D418 ; LDA #$1C STA $D401 ; LDA #$00 STA $D400
    # LDA #$09 STA $D405 ; LDA #$F0 STA $D406 ; LDA #$11 STA $D404 ; RTS
    code = b""
    for value, addr in ((0x00, 0xD40B), (0x00, 0xD412),  # voices 2 and 3 silent
                        (0x0F, 0xD418), (0x1C, 0xD401), (0x00, 0xD400),
                        (0x09, 0xD405), (0xF0, 0xD406), (0x11, 0xD404)):
        code += bytes([0xA9, value, 0x8D, addr & 0xFF, addr >> 8])
    return code + b"\x60"


def make_sid(path: Path, songs: int = 2, title: str = "Fixture Tune") -> Path:
    """PSID v2 with an init routine that holds a triangle note on voice 1."""
    load = 0x1000
    init = _sid_init_code().ljust(0x30, b"\xEA")
    play = b"\x60"
    body = init + play
    header = b"PSID" + struct.pack(
        ">HHHHHHHI", 2, 0x7C, 0, load, load + 0x30, songs, 1, 0
    )
    header += _pad(title, 32) + _pad("trackerpals", 32) + _pad("2026 tests", 32)
    header += struct.pack(">HBBH", 0, 0, 0, 0)
    assert len(header) == 0x7C
    path.write_bytes(header + struct.pack("<H", load) + body)
    return path


def make_nsf(path: Path, songs: int = 3, title: str = "Fixture NSF") -> Path:
    """NSF whose init routine starts a square wave on pulse 1."""
    load = 0x8000
    code = b""
    for value, addr in ((0x01, 0x4015), (0xBF, 0x4000), (0xFD, 0x4002), (0x00, 0x4003)):
        code += bytes([0xA9, value, 0x8D, addr & 0xFF, addr >> 8])
    code += b"\x60"
    init_addr = load
    play_addr = load + len(code)
    code += b"\x60"
    header = b"NESM\x1A" + bytes([1, songs, 1])
    header += struct.pack("<HHH", load, init_addr, play_addr)
    header += _pad(title, 32) + _pad("trackerpals", 32) + _pad("2026", 32)
    header += struct.pack("<H", 16666) + bytes(8) + struct.pack("<H", 20000)
    header += bytes([0, 0]) + bytes(4)
    assert len(header) == 128
    path.write_bytes(header + code)
    return path
