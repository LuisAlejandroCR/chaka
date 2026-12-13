#!/usr/bin/env python3
"""make_clips.py: turns the clip pack of the car screen (clips.bin, JPEG) into one small file per clip for the page (WebP).
The page fetches each clip alone; web/site/js/screen.js reads them. Format of clips.bin: firmware/lib/chaka_core/clip_pack.h.

Usage:  python web/make_clips.py clips.bin [--quality 30]      Needs Pillow. Writes web/site/assets/clips/<name>.clip
  .clip, little-endian: "CLIP" | u8 fps | u8 0 | u16 frames | u32 per frame: length (bits 0-30), bit 31 = exit: this
  frame looks like frame 0, so the loop can be left here without a jump | the WebP images, one after another
"""
import argparse
import io
import pathlib
import struct
import zlib

from PIL import Image

OUT = pathlib.Path(__file__).parent / "site" / "assets" / "clips"
NAMES = ["intro", "home_loop", "home_to_auto", "auto_loop", "auto_to_stop", "stop_loop", "stop_to_auto", "warning",
         "to_unsure", "unsure_loop", "auto_to_driver", "stop_to_driver"]  # by ClipId
UNUSED = {"intro", "warning"}
EXIT = 1 << 31


def read_pack(data):
    """The fps and, by name, the frames of each clip as (jpeg, exit flag)."""
    magic, _, _, fps, clips, frames, size, crc = struct.unpack_from("<8sHHBBHII", data)
    tables = data[32:32 + 8 * (clips + frames)]
    if magic != b"CHKCLIP1" or size > len(data) or zlib.crc32(tables) != crc:
        raise SystemExit("not a whole clip pack")
    out = {}
    for i in range(clips):
        clip, _, first, count, _ = struct.unpack_from("<BBHHH", tables, 8 * i)
        spans = [struct.unpack_from("<II", tables, 8 * (clips + k)) for k in range(first, first + count)]
        out[NAMES[clip]] = [(data[at:at + (n & ~EXIT)], n & EXIT) for at, n in spans]
    return fps, out


def to_webp(jpeg, quality):
    out = io.BytesIO()
    Image.open(io.BytesIO(jpeg)).convert("RGB").save(out, "WEBP", quality=quality, method=6)
    return out.getvalue()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("pack", type=pathlib.Path)
    p.add_argument("--quality", type=int, default=30)
    a = p.parse_args()
    fps, clips = read_pack(a.pack.read_bytes())
    OUT.mkdir(parents=True, exist_ok=True)
    total = 0
    for name, frames in clips.items():
        if name in UNUSED:
            continue
        images = [to_webp(jpeg, a.quality) for jpeg, _ in frames]
        index = [len(image) | flag for image, (_, flag) in zip(images, frames)]
        pack = struct.pack(f"<4sBBH{len(index)}I", b"CLIP", fps, 0, len(index), *index) + b"".join(images)
        (OUT / f"{name}.clip").write_bytes(pack)
        total += len(pack)
        print(f"{name}: {len(index)} frames, {len(pack)} bytes")
    print(f"total: {total} bytes")


if __name__ == "__main__":
    main()
