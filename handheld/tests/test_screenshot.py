"""Takes screenshots from inside the player and compares them with the screen.
Run: python3 handheld/tests/test_screenshot.py (TP_BIN picks another build)."""
from PIL import Image

from test_search import Player


def main() -> None:
    p = Player()
    amiga = p.music / "Amiga" / "Demoscene"
    # The second one is taken while the first one's message is showing.
    p.play("DOWN,SCREENSHOT,SCREENSHOT", amiga)
    shots = sorted((p.data / "screenshots").iterdir())
    assert len(shots) == 2 and all(s.suffix == ".png" for s in shots), shots
    first, second = (Image.open(s).convert("RGB") for s in shots)
    screen = Image.open(p.data / "shot.bmp").convert("RGB")
    assert first.size == screen.size
    top = (0, 40, screen.width, screen.height // 2)  # below the clock, above the message
    assert first.crop(top).tobytes() == screen.crop(top).tobytes()
    whole = (0, 40, screen.width, screen.height)
    assert first.crop(whole).tobytes() == second.crop(whole).tobytes(), "the message is in the picture"
    print("ok")


if __name__ == "__main__":
    main()
