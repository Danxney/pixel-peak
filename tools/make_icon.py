#!/usr/bin/env python3
"""Build launcher icons from the Kenney atlas tiles (grass + player).

Run: python3 tools/make_icon.py   (needs Pillow)
Writes res/mipmap-<density>/ic_launcher.png for every density.
"""
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
TILES = ROOT / "assets" / "tiles.png"
CHARS = ROOT / "assets" / "chars.png"
DENSITIES = {
    "mdpi": 48,
    "hdpi": 72,
    "xhdpi": 96,
    "xxhdpi": 144,
    "xxxhdpi": 192,
}


def atlas_tile(path: Image.Image, idx: int, tile: int, cols: int) -> Image.Image:
    col, row = idx % cols, idx // cols
    x, y = col * (tile + 1), row * (tile + 1)
    return path.crop((x, y, x + tile, y + tile))


def make_icon(size: int) -> Image.Image:
    tiles = Image.open(TILES).convert("RGBA")
    chars = Image.open(CHARS).convert("RGBA")
    grass = atlas_tile(tiles, 1, 18, 20)
    dirt = atlas_tile(tiles, 5, 18, 20)
    player = atlas_tile(chars, 0, 24, 9)

    icon = Image.new("RGBA", (size, size), (110, 195, 232, 255))
    # Ground strip along the bottom: grass row over dirt row.
    strip = max(4, size // 5)
    cell = max(2, size // 6)
    for x in range(0, size, cell):
        g = grass.resize((cell, cell), Image.NEAREST)
        d = dirt.resize((cell, cell), Image.NEAREST)
        icon.paste(g, (x, size - strip), g)
        icon.paste(d, (x, size - strip + cell), d)
    # Player standing on the grass (yellow explorer, char tile 6).
    hero_src = atlas_tile(chars, 6, 24, 9)
    hero_size = int(size * 0.62)
    hero = hero_src.resize((hero_size, hero_size), Image.NEAREST)
    icon.paste(hero, ((size - hero_size) // 2, size - strip - hero_size + cell // 2), hero)
    # A coin at top-left for flavor.
    coin = atlas_tile(tiles, 152, 18, 20)
    cs = max(3, size // 6)
    icon.paste(coin.resize((cs, cs), Image.NEAREST), (size // 12, size // 10),
               coin.resize((cs, cs), Image.NEAREST))
    return icon


def main():
    for density, size in DENSITIES.items():
        out = ROOT / "res" / f"mipmap-{density}"
        out.mkdir(parents=True, exist_ok=True)
        make_icon(size).save(out / "ic_launcher.png")
        make_icon(size).save(out / "ic_launcher_round.png")
        print(f"{density}: {size}px")


if __name__ == "__main__":
    main()
