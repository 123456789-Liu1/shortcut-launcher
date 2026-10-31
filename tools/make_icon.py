# -*- coding: utf-8 -*-
"""生成应用图标 app.ico（纯 stdlib，SDF 抗锯齿，BMP 格式多尺寸条目）。"""
import math, os, struct

def sd_round_rect(x, y, cx, cy, hw, hh, r):
    qx = abs(x - cx) - (hw - r)
    qy = abs(y - cy) - (hh - r)
    ax = qx if qx > 0 else 0.0
    ay = qy if qy > 0 else 0.0
    return math.hypot(ax, ay) + min(max(qx, qy), 0.0) - r

def render(size):
    """返回 RGBA 行列表（top-down）。"""
    px = [[(0, 0, 0, 0)] * size for _ in range(size)]
    c = size / 2.0
    r = size * 0.235
    hw = size / 2.0 - size * 0.02
    for y in range(size):
        for x in range(size):
            fx, fy = x + 0.5, y + 0.5
            d = sd_round_rect(fx, fy, c, c, hw, hw, r)
            a = 0.5 - d
            a = 0.0 if a < 0 else (1.0 if a > 1 else a)
            if a <= 0:
                continue
            t = max(0.0, min(1.0, (fx + fy) / (2.0 * size)))
            # 渐变：#5E8DFF -> #2C63E8
            br = int(94 + (44 - 94) * t)
            bg = int(141 + (99 - 141) * t)
            bb = int(255 + (232 - 255) * t)
            # 顶部柔光
            gl = max(0.0, 1.0 - fy / (size * 0.55)) * 0.10
            br = min(255, int(br + (255 - br) * gl))
            bg = min(255, int(bg + (255 - bg) * gl))
            bb = min(255, int(bb + (255 - bb) * gl))
            px[y][x] = (br, bg, bb, int(a * 255))

    # 2x2 白色圆角方块（应用抽屉意象）
    inset = size * 0.255
    inner = size - inset * 2
    gap = size * (0.075 if size >= 24 else 0.09)
    cell = (inner - gap) / 2.0
    rad = cell * 0.26
    for gy in range(2):
        for gx in range(2):
            x0 = inset + gx * (cell + gap)
            y0 = inset + gy * (cell + gap)
            ccx, ccy = x0 + cell / 2.0, y0 + cell / 2.0
            for y in range(int(y0) - 2, int(y0 + cell) + 2):
                if y < 0 or y >= size:
                    continue
                for x in range(int(x0) - 2, int(x0 + cell) + 2):
                    if x < 0 or x >= size:
                        continue
                    fx, fy = x + 0.5, y + 0.5
                    d = sd_round_rect(fx, fy, ccx, ccy, cell / 2.0, cell / 2.0, rad)
                    a = 0.5 - d
                    a = 0.0 if a < 0 else (1.0 if a > 1 else a)
                    if a <= 0:
                        continue
                    src = px[y][x]
                    na = int(255 * a + src[3] * (1 - a))
                    nr = int(255 * a + src[0] * (1 - a))
                    ng = int(255 * a + src[1] * (1 - a))
                    nb = int(255 * a + src[2] * (1 - a))
                    px[y][x] = (nr, ng, nb, na)
    return px

def bmp_entry(px, size):
    # BITMAPINFOHEADER, biHeight = 2*size (XOR + AND)
    hdr = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 32, 0, size * size * 4, 0, 0, 0, 0)
    xor = bytearray()
    for y in range(size - 1, -1, -1):
        row = px[y]
        for (r, g, b, a) in row:
            xor += bytes((b, g, r, a))
    mask_stride = ((size + 31) // 32) * 4
    mask = bytearray()
    for y in range(size - 1, -1, -1):
        bits = bytearray(mask_stride)
        for x in range(size):
            if px[y][x][3] < 128:
                bits[x >> 3] |= (0x80 >> (x & 7))
        mask += bits
    return hdr + bytes(xor) + bytes(mask)

def main():
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    images = []
    for s in sizes:
        images.append((s, bmp_entry(render(s), s)))
    out = bytearray()
    out += struct.pack('<HHH', 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for (s, data) in images:
        out += struct.pack('<BBBBHHII', s if s < 256 else 0, s if s < 256 else 0, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for (s, data) in images:
        out += data
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_dir = os.path.join(root, 'build')
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, 'app.ico')
    with open(path, 'wb') as f:
        f.write(out)
    print('wrote', path, len(out), 'bytes')

if __name__ == '__main__':
    main()
