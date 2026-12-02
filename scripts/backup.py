#!/usr/bin/env python3
"""Save the Watcher's fingerprints and pictures to a file, or put them back.

    scripts/backup.py [FILE]            save (default: backup/people.json)
    scripts/backup.py --restore [FILE]  replace each person in FILE on the Watcher

Fingerprints are biometric data: the file is written readable by you only, and backup/ is
git-ignored. Restoring forgets each person in the file first, so running it twice doesn't
duplicate anyone.
"""
import argparse, base64, json, os, urllib.error, urllib.parse
from pathlib import Path

from watcher import call

DEFAULT = Path(__file__).resolve().parent.parent / "backup" / "people.json"


def picture(name):
    try:
        return base64.b64encode(call(f"/avatar?name={urllib.parse.quote(name)}")).decode()
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file", nargs="?", type=Path, default=DEFAULT)
    ap.add_argument("--restore", action="store_true")
    a = ap.parse_args()

    if not a.restore:
        fps = json.loads(call("/backup"))
        names = sorted({f["name"] for f in fps})
        data = {"fingerprints": fps, "pictures": {n: p for n in names if (p := picture(n))}}
        a.file.parent.mkdir(exist_ok=True)
        fd = os.open(a.file, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(fd, "w") as f:
            json.dump(data, f)
        print(f"saved {len(fps)} fingerprints of {len(names)} people to {a.file}")
        return

    data = json.loads(a.file.read_text())
    for name in sorted({f["name"] for f in data["fingerprints"]} | set(data["pictures"])):
        q = urllib.parse.quote(name)
        try:
            call(f"/forget?name={q}", "")
        except urllib.error.HTTPError:
            pass  # not on the Watcher yet
        for f in (f for f in data["fingerprints"] if f["name"] == name):
            try:
                call(f"/person?name={q}&tag={urllib.parse.quote(f['tag'])}", f["emb"])
            except urllib.error.HTTPError as e:
                print(f"{name}: {e.read().decode().strip()}")
        if name in data["pictures"]:
            call(f"/avatar?name={q}", base64.b64decode(data["pictures"][name]))
        print(f"restored {name}")


if __name__ == "__main__":
    main()
