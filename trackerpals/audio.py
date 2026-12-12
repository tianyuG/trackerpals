"""Audio output. The real device goes through PortAudio (sounddevice), which
reaches PipeWire through its ALSA plugin, so the headphone jack, USB DACs, I2S
HATs and Bluetooth speakers all work the same way.
"""

from __future__ import annotations

import logging
from typing import Callable

import numpy as np

log = logging.getLogger(__name__)

FillFn = Callable[[int], np.ndarray]  # frames -> (frames, 2) int16


class NullOutput:
    """No sound card: the caller pulls audio by hand. Used by tests and --no-audio."""

    latency = 0.0

    def __init__(self, sample_rate: int, fill: FillFn, device: str | None = None, blocksize: int = 1024):
        self.sample_rate = sample_rate
        self.fill = fill
        self.blocksize = blocksize

    def start(self):
        pass

    def pump(self, frames: int | None = None) -> np.ndarray:
        return self.fill(frames or self.blocksize)

    def close(self):
        pass


class SoundDeviceOutput:
    def __init__(self, sample_rate: int, fill: FillFn, device: str | None = None, blocksize: int = 1024):
        import sounddevice as sd  # imported here so tests run without PortAudio

        self.sample_rate = sample_rate
        self.fill = fill

        def callback(outdata, frames, _time, status):
            if status:
                log.debug("audio status: %s", status)
            try:
                block = fill(frames)
            except Exception:  # never let an exception kill the audio thread
                log.exception("render failed")
                block = np.zeros((frames, 2), dtype=np.int16)
            outdata[:] = block

        self.stream = sd.OutputStream(
            samplerate=sample_rate, channels=2, dtype="int16", blocksize=blocksize,
            device=device, callback=callback, latency="high",
        )

    @property
    def latency(self) -> float:
        return float(self.stream.latency)

    def start(self):
        self.stream.start()

    def close(self):
        self.stream.stop()
        self.stream.close()


def list_devices() -> list[str]:
    try:
        import sounddevice as sd
    except OSError:
        return []
    return [d["name"] for d in sd.query_devices() if d["max_output_channels"] >= 2]
