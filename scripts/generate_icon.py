#!/usr/bin/env python3
"""Generate a clean 512x512 RGBA PNG icon (assets/icon0.png) using stdlib only."""
import math
import os
import struct
import sys
import zlib


def write_png(path, width, height, pixels):
    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 (None)
        raw.extend(pixels[y * width * 4 : (y + 1) * width * 4])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=9)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", idat))
        f.write(chunk(b"IEND", b""))


def rounded_rect_sdf(x, y, cx, cy, hw, hh, r):
    dx = abs(x - cx) - (hw - r)
    dy = abs(y - cy) - (hh - r)
    outside = math.hypot(max(dx, 0.0), max(dy, 0.0))
    inside = min(max(dx, dy), 0.0)
    return outside + inside - r


def mix_color(dst, src, alpha):
    a = max(0.0, min(1.0, alpha))
    inv = 1.0 - a
    return (
        dst[0] * inv + src[0] * a,
        dst[1] * inv + src[1] * a,
        dst[2] * inv + src[2] * a,
        255.0,
    )


def smoothstep(edge0, edge1, x):
    t = max(0.0, min(1.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def segment_dist(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    c1 = vx * wx + vy * wy
    if c1 <= 0.0:
        return math.hypot(px - ax, py - ay)
    c2 = vx * vx + vy * vy
    if c2 <= c1:
        return math.hypot(px - bx, py - by)
    t = c1 / c2
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def render_icon(size=512):
    buf = bytearray(size * size * 4)
    for y in range(size):
        ny = y / (size - 1)
        for x in range(size):
            nx = x / (size - 1)
            # Subtle diagonal navy gradient background
            grad = 0.55 * ny + 0.45 * nx
            bg_r = 10.0 + 16.0 * grad
            bg_g = 17.0 + 28.0 * grad
            bg_b = 34.0 + 52.0 * grad

            # Soft radial PS5 blue glow behind emblem
            gx = (x - 256.0) / 220.0
            gy = (y - 246.0) / 210.0
            glow = math.exp(-(gx * gx + gy * gy) * 1.65)
            col = (
                bg_r + 18.0 * glow,
                bg_g + 56.0 * glow,
                bg_b + 122.0 * glow,
                255.0,
            )

            # Outer rounded card border
            card_d = rounded_rect_sdf(x, y, 256.0, 256.0, 224.0, 224.0, 56.0)
            border_a = 1.0 - smoothstep(0.0, 2.5, abs(card_d + 10.0) - 2.0)
            col = mix_color(col, (60.0, 140.0, 255.0), border_a * 0.42)

            # Folder back tab
            tab_d = rounded_rect_sdf(x, y, 168.0, 160.0, 68.0, 30.0, 16.0)
            if tab_d < 2.0:
                a = 1.0 - smoothstep(-1.0, 1.5, tab_d)
                col = mix_color(col, (32.0, 108.0, 232.0), a)

            # Folder back body
            back_d = rounded_rect_sdf(x, y, 256.0, 256.0, 156.0, 104.0, 26.0)
            if back_d < 2.0:
                a = 1.0 - smoothstep(-1.0, 1.5, back_d)
                col = mix_color(col, (26.0, 92.0, 208.0), a)

            # Inner sheet accent peeking out of folder
            sheet_d = rounded_rect_sdf(x, y, 256.0, 198.0, 128.0, 28.0, 10.0)
            if sheet_d < 2.0:
                a = 1.0 - smoothstep(-1.0, 1.5, sheet_d)
                col = mix_color(col, (218.0, 236.0, 255.0), a * 0.92)

            # Folder front flap with crisp highlight
            front_d = rounded_rect_sdf(x, y, 256.0, 276.0, 156.0, 92.0, 26.0)
            if front_d < 10.0:
                sh = math.exp(-max(front_d, 0.0) * 0.25) * 0.28
                col = mix_color(col, (4.0, 10.0, 24.0), sh)
            if front_d < 2.0:
                a = 1.0 - smoothstep(-1.0, 1.5, front_d)
                fg_t = max(0.0, min(1.0, (y - 184.0) / 184.0))
                flap_col = (
                    52.0 - 18.0 * fg_t,
                    148.0 - 38.0 * fg_t,
                    255.0 - 20.0 * fg_t,
                )
                col = mix_color(col, flap_col, a)
                # Subtle inner sheen on top edge of flap
                edge_a = 1.0 - smoothstep(0.0, 4.0, abs(front_d + 2.0))
                col = mix_color(col, (170.0, 222.0, 255.0), edge_a * 0.45 * a)

            # Stylized bidirectional FTP transfer arrows inside folder front
            # Right-pointing top arrow
            d1 = segment_dist(x, y, 194.0, 254.0, 316.0, 254.0)
            d2 = segment_dist(x, y, 290.0, 228.0, 318.0, 254.0)
            d3 = segment_dist(x, y, 290.0, 280.0, 318.0, 254.0)
            arrow_r = min(d1, d2, d3) - 9.5
            # Left-pointing bottom arrow
            d4 = segment_dist(x, y, 196.0, 306.0, 318.0, 306.0)
            d5 = segment_dist(x, y, 222.0, 280.0, 194.0, 306.0)
            d6 = segment_dist(x, y, 222.0, 332.0, 194.0, 306.0)
            arrow_l = min(d4, d5, d6) - 9.5

            arrow_d = min(arrow_r, arrow_l)
            if arrow_d < 3.0:
                a = 1.0 - smoothstep(-1.0, 1.5, arrow_d)
                col = mix_color(col, (245.0, 250.0, 255.0), a)

            # Subtle dark mask outside rounded icon border for clean corners
            mask_d = rounded_rect_sdf(x, y, 256.0, 256.0, 254.0, 254.0, 72.0)
            out_a = int(max(0.0, min(1.0, 1.0 - smoothstep(-1.0, 1.5, mask_d))) * 255.0)

            idx = (y * size + x) * 4
            buf[idx] = int(max(0.0, min(255.0, col[0])))
            buf[idx + 1] = int(max(0.0, min(255.0, col[1])))
            buf[idx + 2] = int(max(0.0, min(255.0, col[2])))
            buf[idx + 3] = out_a
    return bytes(buf)


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else "assets/icon0.png"
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    pixels = render_icon(512)
    write_png(out_path, 512, 512, pixels)
    print(f"Generated {out_path} ({os.path.getsize(out_path)} bytes)")


if __name__ == "__main__":
    main()
