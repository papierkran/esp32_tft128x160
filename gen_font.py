# -*- coding: utf-8 -*-
"""Generate 16x16 Chinese bitmap font cn_font.h.

Usage:
    python gen_font.py [font_path]

Chinese characters are collected automatically from the sketch (*.ino in this
folder, comments ignored) plus a built-in list of common weather words.
"""
import glob
import os
import re
import sys

from PIL import Image, ImageFont, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))

# Extra words that may come from the weather API (not all appear in the sketch).
EXTRA_CHARS = "晴多云少阴雨阵雷夹雪雹冰粒霰雾霾霭浮尘沙暴冻转间到伴有特地强浓未知无持续风偏微和清劲疾烈东南西北大小中"


def collect_chars():
    cjk = set(EXTRA_CHARS)
    for path in glob.glob(os.path.join(HERE, "*.ino")):
        src = open(path, encoding="utf-8").read()
        src = re.sub(r"//[^\n]*", "", src)
        src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
        cjk.update(re.findall(r"[\u4e00-\u9fff]", src))
    return "".join(sorted(cjk))


def find_font():
    candidates = []
    if len(sys.argv) > 1:
        candidates.append(sys.argv[1])
    if os.environ.get("CN_FONT"):
        candidates.append(os.environ["CN_FONT"])
    candidates += [
        os.path.join(HERE, "MiSans-Medium.otf"),
        os.path.join(HERE, "MiSans-Medium.woff2"),
        os.path.join(HERE, "..", "MiSans", "otf", "MiSans-Medium.otf"),
        os.path.join(HERE, "..", "MiSans", "woff2", "MiSans-Medium.woff2"),
        r"D:\person_data\workfold\projects\esp32\MiSans\otf\MiSans-Medium.otf",
        r"D:\person_data\workfold\tools\esp32\MiSans\otf\MiSans-Medium.otf",
        r"C:\Users\WINNAS\Desktop\workfold\tools\Arduino\MiSans\woff2\MiSans-Medium.woff2",
    ]
    for path in candidates:
        if path and os.path.exists(path):
            return path
    return None


def main():
    chars = collect_chars()
    font_path = find_font()
    if not font_path:
        print("MiSans font not found. Pass font path: python gen_font.py <font>")
        sys.exit(1)
    print("Using font:", font_path)
    font = ImageFont.truetype(font_path, 12)

    entries = []
    for ch in chars:
        img = Image.new("1", (16, 16), 0)
        draw = ImageDraw.Draw(img)
        bbox = draw.textbbox((0, 0), ch, font=font)
        x = (16 - (bbox[2] - bbox[0])) // 2
        y = (16 - (bbox[3] - bbox[1])) // 2
        draw.text((x, y), ch, font=font, fill=1)

        data = []
        for row in range(16):
            val = 0
            for col in range(8):
                if img.getpixel((col, row)):
                    val |= 0x80 >> col
            data.append("0x%02X" % val)
            val = 0
            for col in range(8, 16):
                if img.getpixel((col, row)):
                    val |= 0x80 >> (col - 8)
            data.append("0x%02X" % val)
        entries.append("  // U+%04X %s\n  %s" % (ord(ch), ch, ", ".join(data)))

    out = []
    out.append("// Auto-generated 16x16 bitmap font data")
    out.append("// Characters: " + chars)
    out.append("")
    out.append("#ifndef CN_FONT_H")
    out.append("#define CN_FONT_H")
    out.append("")
    out.append("#include <Arduino.h>")
    out.append("")
    out.append("const uint8_t cn_font_data[][32] PROGMEM = {")
    out.append(",\n".join("  {" + e + "}" for e in entries))
    out.append("};")
    out.append("")
    out.append("const uint16_t cn_font_chars[] PROGMEM = {")
    for ch in chars:
        out.append("  0x%04X, // %s" % (ord(ch), ch))
    out.append("  0")
    out.append("};")
    out.append("")
    out.append("#endif")
    out.append("")

    with open(os.path.join(HERE, "cn_font.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    print("Generated cn_font.h with", len(chars), "characters")


if __name__ == "__main__":
    main()
