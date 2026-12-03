#!/usr/bin/env -S uv run --script
# /// script
# dependencies = ["pillow"]
# ///
"""Use a photo as someone's picture on the Watcher.

    scripts/avatar.py Alice photo.jpg

The photo is cropped to a centred square, so put the face in the middle.
"""
import struct, sys, urllib.parse

from PIL import Image, ImageOps

import watcher

name, photo = sys.argv[1:]
img = ImageOps.fit(ImageOps.exif_transpose(Image.open(photo)).convert("RGB"), (120, 120), Image.Resampling.LANCZOS)
# RGB565, big-endian: the Watcher's LVGL swaps bytes.
body = b"".join(struct.pack(">H", (r >> 3) << 11 | (g >> 2) << 5 | b >> 3) for r, g, b in zip(*[iter(img.tobytes())] * 3))
print(watcher.call(f"/avatar?name={urllib.parse.quote(watcher.short(name))}", body).decode().strip())
