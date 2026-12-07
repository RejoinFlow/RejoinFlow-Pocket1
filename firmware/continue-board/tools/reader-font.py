"""Write a BMP character-cell font for offline TF reading.

The 16 pixel default preserves the legacy output. The 24 and 28 pixel packs
rasterize hinted native glyphs. The 28 pixel pack uses the Medium instance.
"""
import argparse
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

parser = argparse.ArgumentParser()
parser.add_argument("font", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--pixels", type=int, choices=(16, 24, 28), default=16)
args = parser.parse_args()
pixels = args.pixels
legacy = pixels == 16
large = pixels == 28
face = ImageFont.truetype(str(args.font), pixels)
if "Noto Sans SC" not in face.getname()[0]:
    raise SystemExit("Expected the OFL Noto Sans SC source")
try:
    face.set_variation_by_name("Medium" if large else "Regular")
except (ValueError, OSError):
    if large:
        raise SystemExit("Expected Noto Sans SC Medium in the source font")
image = Image.new("1" if legacy else "L", (pixels, pixels))
draw = ImageDraw.Draw(image)
coverage = [0] * 128 + [255] * 128

def cell(character):
    draw.rectangle((0, 0, pixels - 1, pixels - 1), fill=0)
    draw.text((0, {16: 13, 24: 20, 28: 24}[pixels]), character, font=face, anchor="ls",
              fill=1 if legacy else 255)
    return image.tobytes() if legacy else image.point(coverage, mode="1").tobytes()

missing = cell("\uffff")
with args.output.open("wb") as stream:
    stream.write({16: b"CBFONT1\0", 24: b"CBFONT2\0", 28: b"CBFONT3\0"}[pixels])
    empty = bytes(pixels * ((pixels + 7) // 8))
    for code in range(65536):
        glyph = empty if code < 32 or 0xD800 <= code <= 0xDFFF else cell(chr(code))
        stream.write(empty if glyph == missing else glyph)
