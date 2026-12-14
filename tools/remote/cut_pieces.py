#!/usr/bin/env python3
"""cut_pieces.py: makes the four pictures of the control (web/site/assets/remote/*.webp) from the photos of the author.
The photos stay out of the repository: their background is almost flat, so each piece is cut out by its own edge, with
transparency, and the wheel is made round and put on its own axis, or it would wobble when it turns.
It prints the shapes that remote.css and js/remote.js draw over them: the metal edge of the brake and the rubber of the throttle.

Usage:  python tools/remote/cut_pieces.py FOLDER_OF_THE_PHOTOS [--look SHEET.png]
        FOLDER has chaka-pieza-volante, -palanca, -freno and -acelerador (.jpeg, .jpg or .png). --look: a sheet over a light
        color, where a bad edge is seen. Needs numpy, scipy and Pillow.
"""
import argparse
import glob
import os

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as nd

OUT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "web", "site", "assets", "remote"))
IN = 2.0           # px of the photo that the edge goes inwards, so nothing of the background comes along
BUDGET = 150_000   # bytes, the four together
# piece: photo, size in px (three times what a phone shows), quality
PIECES = {"wheel": ("volante", (696, 696), 84), "lever": ("palanca", (None, 630), 84),
          "brake": ("freno", (372, None), 84), "accelerator": ("acelerador", (None, 606), 84)}


def load(folder, name):
    found = [f for e in ("jpeg", "jpg", "png") for f in glob.glob(os.path.join(folder, f"chaka-pieza-{name}.{e}"))]
    if not found:
        raise SystemExit(f"cut_pieces: there is no chaka-pieza-{name} in {folder}")
    return np.asarray(Image.open(found[0]).convert("RGB")).astype(np.float32)


def without_thin(shape, r):
    """The shape, without whatever a disc of r px does not fit in."""
    fits = nd.distance_transform_edt(shape) > r
    return nd.distance_transform_edt(~fits) <= r


def inside(photo, holes):
    """True on the piece. The background is flat, or a slow ramp, between 8 and 17: the piece is what is lighter or darker than
    that. Darker counts too: the black grooves around the hub and under the disc of the lever are not holes."""
    light = nd.gaussian_filter(photo.max(axis=2), 1.2)
    h, w = light.shape
    y, x = (np.mgrid[0:h, 0:w] / max(h, w)).astype(np.float32)
    edge = np.zeros((h, w), bool)
    b = int(min(h, w) * 0.03)
    edge[:b] = edge[-b:] = edge[:, :b] = edge[:, -b:] = True
    terms = np.stack([np.ones_like(x), x, y, x * x, y * y, x * y], 2)
    ramp = terms @ np.linalg.lstsq(terms[edge], light[edge], rcond=None)[0]
    flat = np.abs(light - ramp + 0.7) < 4.2
    flat = without_thin(nd.binary_closing(flat, iterations=2), 16 if holes else 4)
    label, n = nd.label(flat)
    sizes = nd.sum_labels(flat, label, range(1, n + 1))
    out = set(np.unique(label[edge])) - {0}
    if holes:  # what is seen through the wheel
        out |= {i + 1 for i, s in enumerate(sizes) if s > h * w * 0.002}
    mask = ~np.isin(label, list(out))
    around = nd.binary_fill_holes(nd.binary_opening(mask, iterations=6))
    label, n = nd.label(around)
    around = label == 1 + np.argmax(nd.sum_labels(around, label, range(1, n + 1)))
    return mask & around if holes else around


def rim(mask):
    """The outer edge of the wheel, as an ellipse: center, the two radii and how far it is from it."""
    h, w = mask.shape
    cy, cx = nd.center_of_mass(nd.binary_fill_holes(mask))
    t = np.radians(np.arange(0, 360, 0.25))
    r = np.arange(0, max(h, w) * 0.72, 0.25)
    xs, ys = cx + np.outer(np.cos(t), r), cy + np.outer(np.sin(t), r)
    hit = nd.map_coordinates(mask.astype(np.float32), [ys, xs], order=1) > 0.5
    last = hit.shape[1] - 1 - np.argmax(hit[:, ::-1], axis=1)
    x, y = cx + np.cos(t) * r[last], cy + np.sin(t) * r[last]
    for _ in range(4):  # least squares, and the points that are far from it do not vote again
        a = np.linalg.lstsq(np.stack([x * x, y * y, x, y], 1), np.ones(len(x)), rcond=None)[0]
        c = (-a[2] / (2 * a[0]), -a[3] / (2 * a[1]))
        k = 1 + a[0] * c[0] ** 2 + a[1] * c[1] ** 2
        rx, ry = np.sqrt(k / a[0]), np.sqrt(k / a[1])
        off = np.hypot((x - c[0]) / rx, (y - c[1]) / ry) * (rx + ry) / 2 - (rx + ry) / 2
        keep = np.abs(off) < max(1.5, 2.5 * np.std(off))
        x, y = x[keep], y[keep]
    return c, rx, ry, np.abs(off).max(), np.std(off)


def cut(photo, mask):
    """The photo with an opacity: full inside, and an edge of one px. Under the edge goes the color of the piece, not the background."""
    deep = nd.distance_transform_edt(mask)
    alpha = np.clip(nd.gaussian_filter(deep, 1.0) - IN + 0.5, 0, 1)
    near = nd.distance_transform_edt(deep < IN + 2.5, return_distances=False, return_indices=True)
    return np.dstack([photo[near[0], near[1]], alpha * 255])


def shrink(rgba, size):
    """With the color weighed by the opacity, so the edge does not get a halo."""
    a = rgba[..., 3:] / 255
    both = np.dstack([rgba[..., :3] * a, rgba[..., 3]])
    parts = [np.asarray(Image.fromarray(both[..., i].astype(np.float32)).resize(size, Image.LANCZOS)) for i in range(4)]
    alpha = np.clip(parts[3], 0, 255)
    color = np.stack(parts[:3], 2) / np.maximum(alpha[..., None] / 255, 1e-3)
    return Image.fromarray(np.dstack([np.clip(color, 0, 255), alpha]).round().astype(np.uint8), "RGBA")


def outline(shape, n=48):
    """The edge of a shape, in % of its picture: n points, closer together where it turns."""
    h, w = shape.shape
    cy, cx = nd.center_of_mass(shape)
    t = np.radians(np.arange(0, 360, 0.5))
    r = np.arange(0, np.hypot(h, w), 0.25)
    hit = nd.map_coordinates(shape.astype(np.float32), [cy + np.outer(np.sin(t), r), cx + np.outer(np.cos(t), r)], order=1) > 0.5
    far = r[np.argmin(hit, axis=1) - 1]
    p = np.stack([cx + np.cos(t) * far, cy + np.sin(t) * far], 1)
    p = nd.gaussian_filter1d(p, 2, axis=0, mode="wrap")
    kept = list(range(len(p)))
    while len(kept) > n:  # the point that is least missed goes first
        a, b, c = p[np.roll(kept, 1)], p[kept], p[np.roll(kept, -1)]
        area = np.abs((b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (c[:, 0] - a[:, 0]) * (b[:, 1] - a[:, 1]))
        kept.pop(int(np.argmin(area)))
    return p[kept] / (w, h) * 100


def widest(shape):
    """Of the separate parts of a shape, the one that spans the most: the frame, and not what it has inside."""
    label, _ = nd.label(shape)
    spans = [(y.stop - y.start) * (x.stop - x.start) for y, x in nd.find_objects(label)]
    return label == 1 + int(np.argmax(spans))


def metal(light):
    """The frame of a pedal, which a black groove parts from the rubber: the rubber, and the line along the middle of the frame."""
    frame = widest(light > 40)
    whole = without_thin(nd.binary_fill_holes(frame), 40)
    pad = without_thin(widest(whole & ~without_thin(frame, 3)), 40)
    wide = np.median(nd.distance_transform_edt(whole)[nd.binary_dilation(pad) & ~pad])
    return nd.distance_transform_edt(pad) > 4, nd.distance_transform_edt(whole) > wide / 2


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder")
    ap.add_argument("--look")
    a = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    done, shapes, total = {}, {}, 0
    for piece, (name, (w, h), quality) in PIECES.items():
        photo = load(a.folder, name)
        mask = inside(photo, holes=piece == "wheel")
        if piece == "wheel":
            (cx, cy), rx, ry, worst, usual = rim(mask)
            print(f"wheel: center {cx:.1f}, {cy:.1f}, radii {rx:.1f} and {ry:.1f}, the rim is within {worst:.1f} px of it (usual {usual:.2f})")
            # Both radii become the same one, and the axis the middle of the picture.
            r, side = max(rx, ry) + 1, 2048
            yy, xx = (np.mgrid[0:side, 0:side] + 0.5 - side / 2) / (side / 2)
            where = [cy + yy * r * ry / max(rx, ry) - 0.5, cx + xx * r * rx / max(rx, ry) - 0.5]
            photo = np.dstack([nd.map_coordinates(photo[..., i], where, order=1, mode="nearest") for i in range(3)])
            far = np.hypot(xx, yy)
            mask = (nd.map_coordinates(mask.astype(np.float32), where, order=1) > 0.5) | (far > 0.95)
            mask &= far < 1 - 1 / r
        else:
            mask = without_thin(mask, 40 if name != "palanca" else 12)
            rows, cols = np.where(mask.any(axis=1))[0], np.where(mask.any(axis=0))[0]
            box = slice(rows[0], rows[-1] + 1), slice(cols[0], cols[-1] + 1)
            photo, mask = photo[box], mask[box]
        ratio = photo.shape[1] / photo.shape[0]
        size = (w or round(h * ratio), h or round(w / ratio))
        picture = shrink(cut(photo, mask), size)
        path = os.path.join(OUT, piece + ".webp")
        picture.save(path, "WEBP", quality=quality, alpha_quality=90, method=6)
        done[piece] = Image.open(path).convert("RGBA")
        total += os.path.getsize(path)
        print(f"{piece}: {size[0]}x{size[1]}, {os.path.getsize(path)} bytes")
        if piece in ("brake", "accelerator"):
            pad, middle = metal(nd.gaussian_filter(photo.max(axis=2), 1))
            print("  rubber:", ", ".join(f"{x:.1f}% {y:.1f}%" for x, y in outline(pad, 28)))
            print("  middle of the metal:", " ".join(f"{x * size[0] / 100:.0f},{y * size[1] / 100:.0f}" for x, y in outline(middle, 32)))
            shapes[piece] = [[(x * size[0] / 100, y * size[1] / 100) for x, y in outline(m, 32)] for m in (pad, middle)]
    print(f"total: {total} bytes")
    if total > BUDGET:
        raise SystemExit(f"cut_pieces: more than {BUDGET} bytes")
    if a.look:
        sheet = Image.new("RGB", (1800, 1400), "#8FA3B8")
        ImageDraw.Draw(sheet).rectangle((0, 700, 1800, 1400), fill="#09090A")
        x = 6
        for piece, p in done.items():
            for y in (2, 702):
                sheet.paste(p, (x, y), p)
            for line in shapes.get(piece, []):
                ImageDraw.Draw(sheet).line([(x + i, 702 + j) for i, j in line + line[:1]], fill="#EF4444", width=2)
            x += p.width + 10 if p.width < 600 else 700
        sheet.save(a.look)


if __name__ == "__main__":
    main()
