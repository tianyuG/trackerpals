"""Phase 0 screen and touch test.

Shows the screen size and SDL video driver, then draws a dot wherever you
touch. Corner targets show whether touch lines up with the picture. Use the
same --rotate value you will put in config.toml. Exits after 60 s or on a
touch in the centre box.

    SDL_VIDEODRIVER=kmsdrm .venv/bin/python bringup/check_display.py --rotate 90
"""

import argparse
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import pygame  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rotate", type=int, default=0, choices=[0, 90, 180, 270])
    ap.add_argument("--window", action="store_true")
    args = ap.parse_args()
    pygame.display.init()
    pygame.font.init()
    display = pygame.display.set_mode((480, 800) if args.window and args.rotate in (90, 270) else
                                      (800, 480) if args.window else (0, 0),
                                      0 if args.window else pygame.FULLSCREEN)
    pw, ph = display.get_size()
    size = (ph, pw) if args.rotate in (90, 270) else (pw, ph)
    surface = pygame.Surface(size) if args.rotate else display
    w, h = size
    print(f"driver={pygame.display.get_driver()} panel={pw}x{ph} picture={w}x{h} rotate={args.rotate}")

    def logical(pos):
        x, y = pos
        if args.rotate == 90:
            return y, h - 1 - x
        if args.rotate == 180:
            return w - 1 - x, h - 1 - y
        if args.rotate == 270:
            return w - 1 - y, x
        return x, y

    font = pygame.font.Font(None, 36)
    dots = []
    centre = pygame.Rect(0, 0, 200, 80)
    centre.center = (w // 2, h // 2)
    start = time.monotonic()
    running = True
    while running and time.monotonic() - start < 60:
        for e in pygame.event.get():
            if e.type == pygame.QUIT:
                running = False
            elif e.type in (pygame.MOUSEBUTTONDOWN, pygame.MOUSEMOTION) and getattr(e, "buttons", (1,))[0]:
                p = logical(e.pos)
                dots.append(p)
                print(f"touch at {p}")
                if e.type == pygame.MOUSEBUTTONDOWN and centre.collidepoint(p):
                    running = False
        surface.fill((16, 18, 24))
        for corner in [(20, 20), (w - 20, 20), (20, h - 20), (w - 20, h - 20)]:
            pygame.draw.circle(surface, (255, 176, 64), corner, 16, 3)
        pygame.draw.rect(surface, (64, 156, 255), centre, 3)
        surface.blit(font.render("touch here to exit", True, (230, 230, 230)),
                     font.render("touch here to exit", True, (0, 0, 0)).get_rect(center=centre.center))
        info = f"{pygame.display.get_driver()}  {w}x{h}  rotate={args.rotate}"
        surface.blit(font.render(info, True, (230, 230, 230)), (40, 40))
        for d in dots[-200:]:
            pygame.draw.circle(surface, (96, 206, 140), d, 6)
        if args.rotate:
            display.blit(pygame.transform.rotate(surface, -args.rotate), (0, 0))
        pygame.display.flip()
        time.sleep(1 / 60)
    pygame.quit()


if __name__ == "__main__":
    main()
