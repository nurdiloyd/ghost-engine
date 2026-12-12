"""Draws icon-folder-1.png, Home's Open Project icon: a filled folder, 48 x 48,
white with its shape in the alpha, in the spirit of the filled icons beside
it (bold, rounded). Drawn for Ghost Engine, so it carries no licence of theirs.
Pure Python and zlib; run it from this folder (assets/): python3 make-folder-icon.py
"""
import struct
import zlib

SIZE = 48
SAMPLES = 4  # per side of a pixel


def inside_rounded_rectangle(x, y, left, top, right, bottom, radius):
    if x < left or x > right or y < top or y > bottom:
        return False
    nearest_x = min(max(x, left + radius), right - radius)
    nearest_y = min(max(y, top + radius), bottom - radius)
    return (x - nearest_x) ** 2 + (y - nearest_y) ** 2 <= radius * radius


def inside_folder(x, y):
    # The tab, its right side sloping out to the body's top edge.
    tab = inside_rounded_rectangle(x, y, 3, 6, 24, 20, 4)
    slope = 8 <= y <= 14 and 20 <= x <= 24 + (y - 8) * 0.9
    # The body, its top edge a little below the tab's.
    body = inside_rounded_rectangle(x, y, 3, 13, 45, 42, 5)
    return tab or slope or body


def main():
    rows = []
    for pixel_y in range(SIZE):
        row = bytearray()
        for pixel_x in range(SIZE):
            covered = 0
            for sample_y in range(SAMPLES):
                for sample_x in range(SAMPLES):
                    x = pixel_x + (sample_x + 0.5) / SAMPLES
                    y = pixel_y + (sample_y + 0.5) / SAMPLES
                    if inside_folder(x, y):
                        covered += 1
            alpha = round(255 * covered / (SAMPLES * SAMPLES))
            row += bytes([255, 255, 255, alpha])
        rows.append(row)

    raw = b"".join(b"\0" + bytes(row) for row in rows)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)
    with open("icons/icon-folder-1.png", "wb") as output:
        output.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 9)) +
                     chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
