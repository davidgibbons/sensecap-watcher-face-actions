#!/usr/bin/env python3
"""Watch face detections from the Watcher over Wi-Fi.

    scripts/tune.py [--res 0|1|2|3] [--enroll NAME]

--res switches the camera (0=240, 1=416, 2=480 square, 3=640x480) and restarts detection.
Each line shows one face: box size, detector score, pose, and, when the face was good
enough to fingerprint, its cosine similarity to the first fingerprint this run (same
person should sit well above 0.30, the match threshold) and to the previous one,
plus who the Watcher matched and how closely.
--enroll NAME trains one more fingerprint for NAME; look at the camera until the screen says Saved.
"""
import argparse, base64, json, math, time, urllib.parse

from watcher import call as _call

RES = {0: "240x240", 1: "416x416", 2: "480x480", 3: "640x480"}


def call(path, body=None):
    return _call(path, body).decode()


def emb(b64):
    v = [b - 256 if b > 127 else b for b in base64.b64decode(b64)]
    n = math.sqrt(sum(x * x for x in v)) or 1
    return [x / n for x in v]


def cos(a, b):
    return sum(x * y for x, y in zip(a, b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--res", type=int, choices=RES)
    ap.add_argument("--enroll", metavar="NAME")
    a = ap.parse_args()

    if a.res is not None:
        print("sensor:", call("/at", f"AT+SENSOR=1,1,{a.res}"))
        print("face:  ", call("/at", "AT+FACE=-1"))
        print(f"now {RES[a.res]}")

    if a.enroll:
        print(call(f"/enroll?name={urllib.parse.quote(a.enroll)}", ""), end="")
    print("enrolled:", call("/people"), flush=True)

    seq, first, prev = 0, None, None
    while True:
        for item in json.loads(call(f"/faces?after={seq}")):
            seq = item["seq"]
            data = item["event"].get("data", {})
            for f in data.get("faces", []):
                x, y, w, h, score = f["box"]
                line = f"#{seq} {w}x{h}px score {score}% pose {f['pose']}"
                if "emb" in f:
                    e = emb(f["emb"])
                    first = first or e
                    line += f"  vs first {cos(e, first):+.2f}"
                    if prev:
                        line += f"  vs prev {cos(e, prev):+.2f}"
                    prev = e
                    line += f"  -> {f.get('who', 'unknown')} ({f.get('sim', 0):+.2f})"
                else:
                    line += "  (no fingerprint: too small or turned away)"
                print(line, flush=True)
        time.sleep(0.5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
