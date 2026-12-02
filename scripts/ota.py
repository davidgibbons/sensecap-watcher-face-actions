#!/usr/bin/env python3
"""Install the last build on the Watcher over Wi-Fi.

    (cd esp32 && idf.py build) && scripts/ota.py

It restarts into the new firmware. If that build never gets onto Wi-Fi, the next restart
goes back to the previous one.
"""
from pathlib import Path

from watcher import call

BIN = Path(__file__).resolve().parent.parent / "esp32" / "build" / "watcher_face_actions.bin"
print(call("/ota", BIN.read_bytes(), timeout=120).decode().strip())
