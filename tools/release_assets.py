#!/usr/bin/env python3
"""Regenerate Name Swarm store assets.

    python3 tools/release_assets.py --frames forming.png name.png share.png

Writes release/assets/icon.png (64x64), release/website/cover.png (1280x720,
from three 480x480 simulator frames) and release/assets/fonts/
NotoSansSC-subset.otf covering every character in mosaico-ideas.json.
Needs Pillow and fontTools, plus the system DejaVu and Noto Sans CJK fonts.
"""
from __future__ import annotations

import argparse
import json
import random
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTCollection
from PIL import Image, ImageDraw, ImageFont

PROJECT = Path(__file__).resolve().parents[1]
CJK_COLLECTION = Path("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc")
CJK_SC_INDEX = 2  # Simplified Chinese face inside the collection.
LETTER_FONT = Path("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf")  # same face as the app
BLACK = (0, 0, 0)
WHITE = (255, 255, 255)
ORANGE = (255, 76, 0)
FRAME = (46, 46, 46)
ICON_SIZE = 64
COVER_SIZE = (1280, 720)
ORANGE_SHARE = 0.12  # fraction of particles drawn orange, as in the app


def ink_mask(text: str, height: int) -> Image.Image:
    """1-bit mask of text in the app's letter face, cropped to its ink."""
    font = ImageFont.truetype(str(LETTER_FONT), height)
    left, top, right, bottom = font.getbbox(text)
    mask = Image.new("L", (right - left, bottom - top), 0)
    ImageDraw.Draw(mask).text((-left, -top), text, font=font, fill=255)
    return mask


def dotted(draw: ImageDraw.ImageDraw, mask: Image.Image, origin: tuple[float, float],
           pitch: float, radius: float, rng: random.Random, jitter: float = 0.0) -> None:
    """Draw the mask as particles on a grid, like the name on the device."""
    cols, rows = int(mask.width / pitch), int(mask.height / pitch)
    for row in range(rows):
        for col in range(cols):
            if mask.getpixel((int((col + 0.5) * pitch), int((row + 0.5) * pitch))) < 128:
                continue
            x = origin[0] + (col + 0.5) * pitch + rng.uniform(-jitter, jitter)
            y = origin[1] + (row + 0.5) * pitch + rng.uniform(-jitter, jitter)
            colour = ORANGE if rng.random() < ORANGE_SHARE else WHITE
            draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=colour)


def scatter(draw: ImageDraw.ImageDraw, size: tuple[int, int], count: int, radius: float,
            rng: random.Random) -> None:
    for _ in range(count):
        x, y = rng.uniform(0, size[0]), rng.uniform(0, size[1])
        level = rng.randint(70, 160)
        colour = (level, int(level * 0.3), 0) if rng.random() < ORANGE_SHARE else (level,) * 3
        draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=colour)


def make_icon(path: Path) -> None:
    scale = 8  # Draw large, then downsample for smooth edges.
    size = ICON_SIZE * scale
    rng = random.Random(7)
    image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((0, 0, size - 1, size - 1), radius=14 * scale, fill=BLACK)
    scatter(draw, (size, size), 26, 0.9 * scale, rng)
    mask = ink_mask("N", 52 * scale)
    mask = mask.resize((int(mask.width * 38 * scale / mask.height), 38 * scale))
    origin = ((size - mask.width) / 2, (size - mask.height) / 2)
    dotted(draw, mask, origin, 4.2 * scale, 1.55 * scale, rng)
    image.resize((ICON_SIZE, ICON_SIZE), Image.LANCZOS).save(path)


def cjk_font(size: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(str(CJK_COLLECTION), size, index=CJK_SC_INDEX)


def make_cover(path: Path, frames: list[Path]) -> None:
    rng = random.Random(11)
    cover = Image.new("RGB", COVER_SIZE, BLACK)
    draw = ImageDraw.Draw(cover)
    scatter(draw, COVER_SIZE, 420, 1.6, rng)
    panel, gap, top = 360, 40, 270
    left = (COVER_SIZE[0] - 3 * panel - 2 * gap) // 2
    mask = Image.new("L", (panel, panel), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, panel - 1, panel - 1), fill=255)  # round screen
    for index, frame in enumerate(frames):
        shot = Image.open(frame).convert("RGB").resize((panel, panel), Image.LANCZOS)
        x = left + index * (panel + gap)
        draw.ellipse((x - 4, top - 4, x + panel + 3, top + panel + 3), fill=BLACK, outline=FRAME, width=4)
        cover.paste(shot, (x, top), mask)
    title = ink_mask("NAME SWARM", 120)
    title = title.resize((int(title.width * 96 / title.height), 96))
    dotted(draw, title, ((COVER_SIZE[0] - title.width) / 2, 58), 6.0, 2.1, rng, jitter=0.5)
    subtitle = "Write a name  ·  watch it form  ·  share it as a GIF"
    sub_font = cjk_font(32)
    width = draw.textlength(subtitle, font=sub_font)
    draw.text(((COVER_SIZE[0] - width) / 2, 186), subtitle, font=sub_font, fill=(200, 200, 200))
    cover.save(path)


def make_font_subset(path: Path, manifest: Path) -> None:
    data = json.loads(manifest.read_text(encoding="utf-8"))
    text = "".join(p["name"] + p["description"]
                   for p in data["device"]["presentations"].values())
    unicodes = sorted({ord(ch) for ch in text} | set(range(0x20, 0x7F)))
    collection = TTCollection(str(CJK_COLLECTION))
    font = collection.fonts[CJK_SC_INDEX]
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = ["*"]
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=unicodes)
    subsetter.subset(font)
    font.save(str(path))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--frames", nargs=3, type=Path, required=True,
                        help="three 480x480 simulator frames for the cover")
    args = parser.parse_args()
    assets, website = PROJECT / "release/assets", PROJECT / "release/website"
    (assets / "fonts").mkdir(parents=True, exist_ok=True)
    website.mkdir(parents=True, exist_ok=True)
    make_icon(assets / "icon.png")
    make_cover(website / "cover.png", args.frames)
    make_font_subset(assets / "fonts/NotoSansSC-subset.otf", PROJECT / "mosaico-ideas.json")
    print("wrote icon, cover and font subset")


if __name__ == "__main__":
    main()
