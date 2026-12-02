#!/usr/bin/env python3
"""Seed Watcher fingerprints from the faces Immich has already tagged.

    IMMICH_URL=https://photos.example IMMICH_API_KEY=... \\
      uv run --with numpy --with pillow --with opencv-python-headless --with ai-edge-litert \\
      scripts/immich_enroll.py ["Alice" "Bob"] [--since 2023-01-01] [--photos N] [--dry-run] [--avatar-only]

With no names it takes WFA_PEOPLE (see scripts/watcher.py). A name matches the Immich
person of that name, or the only one whose first name it is. For each person it downloads preview images of all their tagged faces
(or those taken since --since; faces change, so recent photos match better) to memory
(nothing is written to disk), runs the same detector and fingerprint model the Watcher
runs, averages the results and saves them on the Watcher under the name given, tagged "immich".
That sits alongside any on-device enrolment, so photos add to the camera fingerprint
rather than replace it. It also copies each person's Immich profile picture to the Watcher,
shown while it confirms who they are (--avatar-only does just that). Phone photos look different from the Watcher's camera, so expect
lower match scores than on-device enrolment gives.
"""
import argparse, base64, io, json, os, sys, urllib.parse, urllib.request
from pathlib import Path

import watcher

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
GROVE = ROOT / "third_party" / "grove-vision-face-embedding"

# compute_embedding.py imports tflite_runtime or full TensorFlow; LiteRT is the same
# interpreter in a small wheel.
import ai_edge_litert.interpreter as _litert
sys.modules["tflite_runtime"] = type(sys)("tflite_runtime")
sys.modules["tflite_runtime.interpreter"] = _litert
sys.path.insert(0, str(GROVE))
import compute_embedding as ce  # noqa: E402

KEEP_MIN = 0.40  # drop photos whose fingerprint disagrees with the group (mis-tags, odd angles)
MATCH_MIN = 0.30  # must match MATCH_MIN in esp32/main/people.h


def immich(path, body=None):
    req = urllib.request.Request(os.environ["IMMICH_URL"].rstrip("/") + path,
                                 data=None if body is None else json.dumps(body).encode(),
                                 headers={"x-api-key": os.environ["IMMICH_API_KEY"],
                                          "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def save(path, body):
    try:
        return watcher.call(path, body).decode().strip()
    except urllib.error.HTTPError as e:  # 409 when too like someone else
        return e.read().decode().strip()


def find(by_name, name):
    """The Immich person called name, or the only one with name as their first name."""
    if name.casefold() in by_name:
        return by_name[name.casefold()]
    hits = [p for full, p in by_name.items() if full.split()[0] == name.casefold()]
    return hits[0] if len(hits) == 1 else None


def avatar(person_id):
    """Immich's profile picture as 120x120 RGB565, big-endian (the Watcher's LVGL swaps bytes)."""
    img = Image.open(io.BytesIO(immich(f"/api/people/{person_id}/thumbnail"))).convert("RGB")
    rgb = np.asarray(img.resize((120, 120), Image.LANCZOS)).astype(np.uint16)
    px = ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)
    return px.astype(">u2").tobytes()


def face_crop(img, face):
    """Square crop around Immich's face box, with the face ~40% of the side like a Watcher frame."""
    sx, sy = img.width / face["imageWidth"], img.height / face["imageHeight"]
    x1, y1, x2, y2 = (face["boundingBoxX1"] * sx, face["boundingBoxY1"] * sy,
                      face["boundingBoxX2"] * sx, face["boundingBoxY2"] * sy)
    cx, cy, half = (x1 + x2) / 2, (y1 + y2) / 2, max(x2 - x1, y2 - y1) * 1.25
    crop = img.crop((int(cx - half), int(cy - half), int(cx + half), int(cy + half)))
    # The Watcher sees faces at roughly 60-110 px; shrink so detail levels are similar.
    return crop.resize((256, 256), Image.BILINEAR)


def fingerprints(pipe, person_id, limit, since):
    page, out = 1, []
    query = {"personIds": [person_id], "type": "IMAGE", "size": 100}
    if since:
        query["takenAfter"] = f"{since}T00:00:00.000Z"
    while len(out) < limit:
        res = json.loads(immich("/api/search/metadata", {**query, "page": page}))
        items = res["assets"]["items"]
        for asset in items:
            if len(out) >= limit:
                break
            faces = [f for f in json.loads(immich(f"/api/faces?id={asset['id']}"))
                     if (f.get("person") or {}).get("id") == person_id]
            if not faces:
                continue
            img = Image.open(io.BytesIO(immich(f"/api/assets/{asset['id']}/thumbnail?size=preview"))).convert("RGB")
            try:
                out.append(pipe.compute(face_crop(img, faces[0]))["embedding"])
                if len(out) % 50 == 0:
                    print(f"  {len(out)} faces...", flush=True)
            except RuntimeError:  # detector found no usable face in the crop
                pass
        if not res["assets"].get("nextPage"):
            break
        page += 1
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("names", nargs="*", help="Immich person names (default: WFA_PEOPLE)")
    ap.add_argument("--photos", type=int, default=10**9, help="cap per person (default: all)")
    ap.add_argument("--since", metavar="YYYY-MM-DD", help="only photos taken on or after this date")
    ap.add_argument("--dry-run", action="store_true", help="compute and report, don't save")
    ap.add_argument("--avatar-only", action="store_true", help="only copy profile pictures")
    a = ap.parse_args()
    for var in ("IMMICH_URL", "IMMICH_API_KEY"):
        if not os.environ.get(var):
            sys.exit(f"set {var}")
    names = a.names or watcher.people()
    if not names:
        sys.exit("name some people, or set WFA_PEOPLE")

    pipe = ce.FaceEmbeddingPipeline(str(ce.SCRFD_TFLITE), str(ce.DEPLOYED_EMBEDDING_TFLITE))
    people = json.loads(immich("/api/people?withHidden=false&size=1000"))["people"]
    by_name = {p["name"].casefold(): p for p in people if p["name"]}

    done = {}  # name -> (all fingerprints, saved fingerprint)
    for name in names:
        p = find(by_name, name)
        if not p:
            print(f"{name}: no such person in Immich (or more than one)"); continue
        short = urllib.parse.quote(watcher.short(name))
        if not a.dry_run:
            print(f"{name} picture: {save(f'/avatar?name={short}', avatar(p['id']))}")
        if a.avatar_only:
            continue
        embs = fingerprints(pipe, p["id"], a.photos, a.since)
        if len(embs) < 3:
            print(f"{name}: only {len(embs)} usable faces, skipped"); continue
        e = np.array(embs)
        mean = ce.l2_normalize(e.mean(0))
        keep = e[e @ mean >= KEEP_MIN]
        mean = ce.l2_normalize(keep.mean(0))
        sims = keep @ mean
        print(f"{name}: {len(embs)} faces, kept {len(keep)}, agreement {sims.min():.2f}..{sims.max():.2f}")
        done[name] = (e, mean)
        if a.dry_run:
            continue
        b64 = base64.b64encode(np.clip(ce.round_half_away_from_zero(mean * 127), -127, 127).astype(np.int8).tobytes()).decode()
        print(f"  fingerprint: {save(f'/person?tag=immich&name={short}', b64)}")

    if len(done) > 1:
        report(done)


def report(done):
    """Score every photo (including the ones dropped above) against every saved fingerprint,
    the way the Watcher would: best match wins if it is at least MATCH_MIN."""
    names = list(done)
    means = np.array([done[n][1] for n in names])
    print("\nEach photo vs each fingerprint (median cosine; photo rows, fingerprint columns):")
    print(" " * 8 + "".join(f"{n[:8]:>9}" for n in names))
    for n in names:
        sims = done[n][0] @ means.T
        print(f"{n[:8]:8}" + "".join(f"{np.median(sims[:, j]):+9.2f}" for j in range(len(names))))
    print(f"\nWhat the Watcher would say for each person's photos (match at >= {MATCH_MIN}):")
    for i, n in enumerate(names):
        sims = done[n][0] @ means.T
        best, top = sims.argmax(1), sims.max(1)
        right = np.mean((best == i) & (top >= MATCH_MIN))
        wrong = np.mean((best != i) & (top >= MATCH_MIN))
        print(f"  {n}: right {right:.0%}, wrong person {wrong:.0%}, unknown {1 - right - wrong:.0%}")



if __name__ == "__main__":
    main()
