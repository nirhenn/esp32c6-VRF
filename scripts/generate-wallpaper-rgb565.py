#!/usr/bin/env python3
"""Generate the flash-resident, design-darkened LVGL wallpaper asset."""

from pathlib import Path
import struct
import sys

from PIL import Image


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: generate-wallpaper-rgb565.py INPUT.jpg OUTPUT.rgb565",
              file=sys.stderr)
        return 2

    source = Path(sys.argv[1])
    destination = Path(sys.argv[2])
    image = Image.open(source).convert("RGB").resize((480, 480))
    output = bytearray()

    # The accepted design uses a 55% black overlay at the top, increasing to
    # 78% at the bottom. Baking it into RGB565 avoids a 460 KiB runtime JPEG
    # decode allocation on the no-PSRAM ESP32-C6.
    for y in range(480):
        light = 0.45 - (0.23 * y / 479)
        for red, green, blue in (image.getpixel((x, y)) for x in range(480)):
            red = round(red * light)
            green = round(green * light)
            blue = round(blue * light)
            rgb565 = ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3)
            output.extend(struct.pack("<H", rgb565))

    destination.write_bytes(output)
    if len(output) != 480 * 480 * 2:
        raise RuntimeError("unexpected RGB565 output size")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
