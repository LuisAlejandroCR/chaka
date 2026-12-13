#!/usr/bin/env python3
"""make_road.py: cuts the picture of the table in three parts, so the cardboard can run under the car.
desk.webp: the table and the cardboard, flat and without the car. car.webp: the car with its shadow. road.webp: the marks of
the cardboard seen from above, as darkness over desk.webp, which is a little brighter where the marks go.
Run: python web/make_road.py clear.png [folder]   Needs numpy, scipy and Pillow. Prints the object "road" of scene.json.
"""
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import gaussian_filter, map_coordinates
from scipy.sparse import csr_matrix
from scipy.sparse.linalg import spsolve

W, H = 2000, 1125
# Four points on the two long edges of the cardboard: far left, far right, near right, near left. ASPECT is length / width.
EDGES, ASPECT = [(1160, 148), (1530, 295), (1044, 615), (690, 378)], 1.319
# The plane of the marks, in widths of the cardboard: across, along (0 is the far end), and its size in pixels.
ACROSS, ALONG, UNIT = (-.04, 1.04), (-.04, 2.96), 474
TILE, FADE = 3 * UNIT, (.12, .8)
LIGHT = 1.16  # how much brighter desk.webp is under the marks

# The outline of the cardboard, along the left edge from the near end and back along the right one.
OUTLINE = [(-40, 734), (-40, 1260), (60, 1240), (278, 1113), (500, 969), (735, 818), (892, 712), (1044, 613), (1240, 486), (1497, 322),
           (1531, 294), (1160, 148), (915, 270), (690, 378), (528, 457), (300, 569)]
# The car, in pixels of a crop that starts at (140, 480) and is 2.5 times larger.
CAR = [(543, 52), (735, 168), (760, 160), (800, 158), (862, 180), (862, 92), (915, 116), (926, 98), (950, 90), (976, 96), (998, 130), (1000, 158),
       (1022, 166), (1045, 155), (1075, 158), (1098, 190), (1101, 225), (1082, 246), (1056, 252), (1056, 272), (1100, 315), (1130, 345), (1143, 380),
       (1141, 402), (1128, 415), (1128, 440), (1108, 448), (1106, 508), (1150, 520), (1195, 555), (1225, 600), (1234, 650), (1226, 710), (1200, 765),
       (1160, 810), (1110, 840), (1060, 850), (1010, 842), (972, 815), (940, 770), (920, 705), (890, 735), (850, 755), (800, 742), (770, 770),
       (795, 800), (810, 850), (810, 910), (790, 970), (750, 1030), (700, 1075), (640, 1103), (600, 1102), (550, 1077), (510, 1032), (480, 960),
       (472, 918), (430, 922), (380, 907), (300, 862), (230, 803), (180, 750), (150, 752), (120, 725), (85, 683), (60, 622), (57, 570), (75, 510),
       (110, 465), (150, 440), (200, 430), (235, 432), (250, 420), (290, 408), (322, 400), (305, 380)]
CLEAR = [[(845, 182), (862, 186), (862, 228), (914, 240), (914, 300), (880, 345), (850, 345), (836, 250)],  # only acrylic: the road shows a bit
         [(1058, 285), (1100, 325), (1130, 360), (1132, 385), (1108, 392), (1104, 352), (1080, 345), (1058, 330)],
         [(945, 490), (1078, 462), (1078, 505), (1010, 526), (950, 530)]]


def homography(src, dst):
    m, b = [], []
    for (x, y), (u, v) in zip(src, dst):
        m += [[x, y, 1, 0, 0, 0, -u * x, -u * y], [0, 0, 0, x, y, 1, -v * x, -v * y]]
        b += [u, v]
    return np.append(np.linalg.solve(m, b), 1).reshape(3, 3)


def land(m, x, y):
    p = np.einsum("ij,j...->i...", m, np.stack([x, y, np.ones_like(x)]).astype(float))
    return p[0] / p[2], p[1] / p[2]


TO_PICTURE = homography([(0, 0), (1, 0), (1, ASPECT), (0, ASPECT)], EDGES)
TO_PLANE = np.linalg.inv(TO_PICTURE)
YY, XX = np.mgrid[0:H, 0:W].astype(float)


def shape(*polygons, soft=0.):
    big = Image.new("L", (W * 3, H * 3))
    for p in polygons:
        ImageDraw.Draw(big).polygon([(x * 3 + 1, y * 3 + 1) for x, y in p], fill=255)
    m = np.asarray(big.resize((W, H), Image.BOX)) / 255.
    return gaussian_filter(m, soft) if soft else m


def blob(x, y, rx, ry, soft=8.):
    return gaussian_filter((((XX - x) / rx) ** 2 + ((YY - y) / ry) ** 2 < 1).astype(float), soft)


def clone(a, mask, dx, dy, ignore=None):
    """Poisson clone: the texture comes from (x + dx, y + dy), the colors of the border from the picture, except where ignore is true."""
    mask, ignore = mask.copy(), np.zeros(mask.shape, bool) if ignore is None else ignore & ~mask
    mask[[0, -1]] = mask[:, [0, -1]] = False
    out, (ys, xs) = a.copy(), np.nonzero(mask)
    n = len(ys)
    at = -np.ones(mask.shape, int)
    at[ys, xs] = np.arange(n)
    sy, sx = np.clip(ys + dy, 1, H - 2), np.clip(xs + dx, 1, W - 2)
    r, c, v, b, own = [np.arange(n)], [np.arange(n)], [], np.zeros((n, 3)), np.zeros(n)
    for oy, ox in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        ny, nx = ys + oy, xs + ox
        j = at[ny, nx]
        inside, use = j >= 0, ~ignore[ny, nx]
        own += use
        r.append(np.nonzero(inside)[0]), c.append(j[inside]), v.append(np.full(inside.sum(), -1.))
        border = ~inside & use
        b[border] += a[ny[border], nx[border]]
        b += (a[sy, sx] - a[sy + oy, sx + ox]) * use[:, None]
    v.insert(0, own)
    m = csr_matrix((np.concatenate(v), (np.concatenate(r), np.concatenate(c))), shape=(n, n))
    for k in range(3):
        out[ys, xs, k] = spsolve(m, b[:, k])
    return np.clip(out, 0, 255)


def even_light(a, known):
    """The light and the color of the cardboard without its marks: a smooth surface through the pixels that are only cardboard."""
    ys, xs = np.nonzero(known)
    pick = np.random.default_rng(1).choice(len(ys), 60000, replace=False)
    ys, xs = ys[pick], xs[pick]

    def terms(x, y, n):
        x, y = x / 700 - 1, y / 560 - 1
        return np.stack([x ** i * y ** j for i in range(n + 1) for j in range(n + 1 - i)], -1)
    logs, out = np.log(gaussian_filter(a, (2, 2, 0)) + 1), np.zeros_like(a)
    light = logs.mean(-1)
    for k, (values, n) in enumerate([(light, 5)] + [(logs[..., c] - light, 2) for c in range(3)]):
        v, t, w = values[ys, xs], terms(xs, ys, n), np.ones(len(ys))
        for _ in range(8):
            f = np.linalg.lstsq(t * w[:, None], v * w, rcond=None)[0]
            e = v - t @ f
            w = 1 / (1 + (e / (1.5 * np.median(abs(e)) + 1e-6)) ** 2)
        full = (terms(XX[::4, ::4].ravel(), YY[::4, ::4].ravel(), n) @ f).reshape(XX[::4, ::4].shape)
        full = map_coordinates(full, [YY / 4, XX / 4], order=1, mode="nearest")
        out += full[..., None] if k == 0 else np.eye(3)[k - 1] * full[..., None]
    return np.clip(np.exp(out) - 1, 8, 235)


def fade(along):
    return np.clip((along - FADE[0]) / (FADE[1] - FADE[0]), 0, 1)


def make(path):
    a = np.asarray(Image.open(path).convert("RGB")).astype(float)
    card = shape(OUTLINE)
    crop = lambda p: [(x / 2.5 + 140, y / 2.5 + 480) for x, y in p]
    car = shape(crop(CAR))
    # The table, where something covered it or left a smudge: wood from farther along the same planks.
    b = clone(a, (shape(crop(CAR), soft=3) > .02) & (card < .5), 112, -56, card >= .5)
    b = clone(b, blob(1050, 712, 48, 78) > .05, 118, -78)
    b = clone(b, blob(645, 168, 48, 34) > .05, 92, -38)
    b = clone(b, (blob(1262, 178, 62, 44) > .05) & (card < .5), 125, 46, card >= .5)
    # Where the picture is blurred, the planks and their shadow go on a little more: a phone shows that part.
    b = clone(b, (shape([(1226, 480), (1350, 396), (1350, 800), (1226, 890)]) > .5) & (card < .5), -116, 77, card >= .5)
    u, along = land(TO_PLANE, XX, YY)
    shadow = shape([(150, 640), (250, 600), (430, 560), (600, 560), (640, 690), (760, 800), (640, 890), (500, 985), (330, 960), (180, 850), (140, 730)], soft=14)
    blurred = (XX > 1232) & (YY > 320)
    known = (shape(OUTLINE, soft=8) > .97) & (shadow < .02) & ~blurred & (blob(650, 485, 90, 60) < .02) & (blob(1225, 200, 90, 60) < .02)
    flat = even_light(a, known)
    inner = np.clip(shape(OUTLINE, soft=2.5) * 2 - 1, 0, 1)  # the edge of the cardboard stays as it is in the picture
    inner = np.maximum(inner, card * (blurred | (car > 0)))
    marks = fade(along) * card
    wood = b * (1 - .75 * gaussian_filter(card, 7) * (blurred & (XX > 1330)) * (card < 1))[..., None]
    desk = wood * (1 - inner[..., None]) + flat * inner[..., None]
    desk *= (1 / (1 - marks * (1 - 1 / LIGHT)))[..., None]
    return a, flat, card, car, shadow, known, desk, crop


def cut_car(a, flat, card, car, zone, crop):
    """The car, its shadow as darkness over the cardboard and the small light in front of it as brightness."""
    ground = card * (gaussian_filter(car, 1.5) < .01) * (XX < 1232)
    bright = lambda soft: gaussian_filter(a.mean(-1) * ground, soft) / np.maximum(gaussian_filter(ground, soft), 1e-4) / flat.mean(-1)
    near = np.where(gaussian_filter(ground, 5) > .02, bright(5), bright(16))
    dark = np.clip(1 - near, 0, .95) * zone * card
    glow = np.clip((bright(2) - 1.04) * flat.mean(-1) / (255 - flat.mean(-1)), 0, 1) * blob(604, 618, 26, 34, 7)
    # The tires are round and the outline is not: the dark pixels that touch it are tire too.
    solid = np.maximum(car, np.clip(gaussian_filter(car, 2.5) * 4 - .2, 0, 1) * np.clip((58 - a.mean(-1)) / 24, 0, 1) * (YY > 650))
    for p in CLEAR:
        solid *= 1 - .42 * shape(crop(p), soft=1.2)
    color, alpha = np.zeros_like(a) + (14, 8, 4), dark
    for c, m in ((np.array([232, 236, 255.]), glow), (a, solid)):
        total = m + alpha * (1 - m)
        color = (c * m[..., None] + color * (alpha * (1 - m))[..., None]) / np.maximum(total, 1e-4)[..., None]
        alpha = total
    alpha[alpha < .012] = 0
    ys, xs = np.nonzero(alpha)
    box = [int(xs.min()), int(ys.min()), int(np.ptp(xs)) + 1, int(np.ptp(ys)) + 1]
    out = np.dstack([np.where(alpha[..., None] > 0, color, (14, 8, 4)), alpha * 255])
    return Image.fromarray(out.round().clip(0, 255).astype(np.uint8)).crop((box[0], box[1], box[0] + box[2], box[1] + box[3])), box


def marks_from_above(a, flat, known):
    """The marks of the free cardboard seen from above, as the logarithm of how much they darken or light it. Holes are filled
    with the same cardboard, mirrored."""
    n = round((ACROSS[1] - ACROSS[0]) * UNIT)
    vv, uu = np.mgrid[0:TILE, 0:n].astype(float)
    px, py = land(TO_PICTURE, uu / UNIT + ACROSS[0], vv / UNIT + ALONG[0])
    look = lambda m: map_coordinates(m, [py, px], order=1, cval=0)
    ok, light = look(known.astype(float)) > .99, look(np.log((a.mean(-1) + 1) / (flat.mean(-1) + 1)))
    even = lambda s: gaussian_filter(light * ok, s) / np.maximum(gaussian_filter(ok.astype(float), s), 1e-3)
    d, w = (light - even(20)) * ok, gaussian_filter(gaussian_filter(ok.astype(float), 3) > .97, 4, output=float)
    d = d * w + np.roll(d * w, 150, 0)[:, ::-1] * (1 - w)
    side = 48
    d[:, :side], d[:, -side:] = d[:, side:2 * side][:, ::-1], d[:, -2 * side:-side][:, ::-1]
    return d


def make_tile(a, flat, known):
    d = marks_from_above(a, flat, known)
    at = lambda t: round((t - ALONG[0]) * UNIT)
    lap, rows, n = 46, [], d.shape[1]
    # Stretches of the same cardboard, as it is and mirrored, so a mark never comes back soon in the same place.
    pieces = [d[at(.42):at(1.5)], d[at(1.02):at(1.74), ::-1], d[at(.84):at(1.27)][::-1, ::-1], d[at(.36):at(1.6), ::-1]]
    tile, k = np.zeros((TILE, n)), 0
    weight = np.zeros((TILE, 1))
    for i, p in enumerate(pieces):
        size = len(p) if i < 3 else TILE - k + lap
        ramp = np.minimum(1, np.minimum(np.arange(size) + 1, np.arange(size)[::-1] + 1) / lap)[:, None]
        where = (k + np.arange(size)) % TILE
        np.add.at(tile, where, p[:size] * ramp)
        np.add.at(weight, where, ramp)
        k += size - lap
    tile /= weight
    rng, wrap = np.random.default_rng(7), ("wrap", "nearest")
    vv, uu = np.mgrid[0:TILE, 0:n].astype(float)
    slow = lambda s, seed: (lambda m: m / m.std())(gaussian_filter(np.random.default_rng(seed).normal(size=(TILE, n)), s, mode=wrap))
    # The ribs inside the cardboard: faint lines across it, stronger in some places.
    ribs = np.cos(2 * np.pi * vv * round(TILE / 11) / TILE + .5 * slow((60, 90), 3)) * np.clip(.6 + .5 * slow((70, 50), 4), 0, 1.6)
    tile = gaussian_filter(tile * 1.35, (1.2, .5), mode=wrap) + .013 * ribs
    # Marks of use: a strip of paper tape, the ring of a cup and a few stains.
    edge = slow((2, 9), 5)
    y0, x1 = TILE * .47, n * .43
    inside = lambda m: np.clip(m, 0, 1)
    tape = inside(vv - y0 - .6 * edge + .05 * uu) * inside(y0 + 50 - vv - .05 * uu + .6 * edge) * inside(x1 - uu + 2.2 * edge)
    rim = np.maximum(0, gaussian_filter(tape, 2.2) * (1 - gaussian_filter(tape, .7)))
    tile = tile * (1 - .55 * tape) + tape * (.085 + .014 * slow((3, 14), 6)) - .55 * rim
    r = np.hypot(uu - n * .7, (vv - TILE * .8)) + 1.2 * slow(12, 8)
    turn = np.arctan2(vv - TILE * .8, uu - n * .7)
    tile -= (.17 * np.exp(-((r - 52) / 2.4) ** 2) + .04 * (r < 52)) * np.clip(.62 + .5 * np.cos(turn - 1) + .2 * slow(9, 9), 0, 1)
    for x, y, s, dark in zip(rng.uniform(.06, .94, 26), rng.uniform(0, 1, 26), rng.uniform(1.2, 4.5, 26), rng.uniform(.06, .2, 26)):
        dy = (vv - y * TILE + TILE / 2) % TILE - TILE / 2
        tile -= dark * np.exp(-((uu - x * n) ** 2 + (dy * 1.15) ** 2) / s ** 2)
    alpha = np.clip(1 - np.exp(tile) / LIGHT, 0, .75)
    alpha = np.round(alpha / .0125) * .0125
    return Image.fromarray(np.dstack([np.full((TILE, n, 3), (24, 12, 5)), alpha * 255]).round().astype(np.uint8))


if __name__ == "__main__":
    folder = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "site", "assets")
    a, flat, card, car, shadow, known, desk, crop = make(sys.argv[1])
    image, box = cut_car(a, flat, card, car, shadow, crop)
    parts = {"desk": (Image.fromarray(desk.round().clip(0, 255).astype(np.uint8)), dict(quality=87)),
             "car": (image, dict(quality=84, alpha_quality=90)), "road": (make_tile(a, flat, known), dict(quality=60, alpha_quality=70))}
    for name, (im, options) in parts.items():
        out = os.path.join(folder, name + ".webp")
        im.save(out, method=6, **options)
        print(f"{name}.webp {im.size} {os.path.getsize(out) / 1024:.0f} KB")
    corner = lambda u, t: [round(float(v), 2) for v in land(TO_PICTURE, np.array(u), np.array(t))]
    quad = [corner(ACROSS[0], ALONG[0]), corner(ACROSS[1], ALONG[0]), corner(ACROSS[1], ALONG[1]), corner(ACROSS[0], ALONG[1])]
    print("car box", box)
    print(json.dumps({"quad": quad, "size": [round((ACROSS[1] - ACROSS[0]) * UNIT), round((ALONG[1] - ALONG[0]) * UNIT)], "tile": "assets/road.webp",
                      "length": TILE, "origin": [575, 812], "fade": [round((f - ALONG[0]) * UNIT) for f in FADE], "outline": OUTLINE}))
