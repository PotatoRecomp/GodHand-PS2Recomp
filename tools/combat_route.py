"""Writes a repeatable Stage 1 combat route for PS2_INPUT_SCRIPT.

--auto-start reaches the street in front of the saloon by about vblank 1550; from TAKE_OVER on, this
script replaces its Start presses with Square combos and a Triangle now and then, so the enemies that
walk up to Gene get fought instead of the pause menu opening every three seconds.

    python tools/combat_route.py > route.txt
    set PS2_INPUT_SCRIPT=route.txt
    GodHand.exe --max-vblanks 7000
"""
import sys

TAKE_OVER = 1600  # before --auto-start's Start press at vblank 1610
SECONDS = 90
SQUARE, TRIANGLE, NONE = 0xFFFF & ~(1 << 15), 0xFFFF & ~(1 << 12), 0xFFFF


def route():
    yield TAKE_OVER, NONE
    for vb in range(TAKE_OVER + 30, TAKE_OVER + 60 * SECONDS, 10):
        press = TRIANGLE if (vb - TAKE_OVER) % 300 < 10 else SQUARE
        yield vb, press
        yield vb + 5, NONE


if __name__ == "__main__":
    sys.stdout.writelines(f"{vb} {b:04x}\n" for vb, b in route())
