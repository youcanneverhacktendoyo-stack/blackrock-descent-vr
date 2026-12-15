"""Procedural texture generation for Blackrock Descent, authored via Blender's image API."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import math
import numpy as np
import bpy
from common import (save_image, fbm, periodic_noise, normal_from_height, smoothstep,
                    clamp01, srgb_to_linear, TEXDIR)


def _rgba(h, w, color, alpha=1.0):
    arr = np.zeros((h, w, 4), dtype=np.float32)
    arr[..., 0] = color[0]
    arr[..., 1] = color[1]
    arr[..., 2] = color[2]
    arr[..., 3] = alpha
    return arr


def _mix(a, b, t):
    t = t[..., None]
    return a * (1 - t) + b * t


def _soft_circle(canvas, cx, cy, radius, color, alpha=1.0, hardness=0.35, wrap=True):
    h, w = canvas.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    dx = xx - cx
    dy = yy - cy
    if wrap:
        dx = (dx + w / 2) % w - w / 2
        dy = (dy + h / 2) % h - h / 2
    d = np.sqrt(dx * dx + dy * dy)
    m = 1.0 - smoothstep((d - radius * (1 - hardness)) / max(radius * hardness, 1e-3))
    m = m * alpha
    for c in range(3):
        canvas[..., c] = canvas[..., c] * (1 - m) + color[c] * m
    if canvas.shape[2] > 3:
        canvas[..., 3] = np.maximum(canvas[..., 3], m)


def _ellipse(canvas, cx, cy, rx, ry, angle, color, alpha=1.0, hardness=0.25):
    h, w = canvas.shape[:2]
    r = max(rx, ry)
    x0 = max(0, int(cx - r - 2)); x1 = min(w, int(cx + r + 2))
    y0 = max(0, int(cy - r - 2)); y1 = min(h, int(cy + r + 2))
    if x1 <= x0 or y1 <= y0:
        return
    yy, xx = np.mgrid[y0:y1, x0:x1]
    dx = xx - cx
    dy = yy - cy
    ca, sa = math.cos(angle), math.sin(angle)
    ex = (dx * ca + dy * sa) / max(rx, 1e-3)
    ey = (-dx * sa + dy * ca) / max(ry, 1e-3)
    d = np.sqrt(ex * ex + ey * ey)
    m = 1.0 - smoothstep((d - (1.0 - hardness)) / max(hardness, 1e-3))
    m = m * alpha
    sub = canvas[y0:y1, x0:x1]
    for c in range(3):
        sub[..., c] = sub[..., c] * (1 - m) + color[c] * m
    if canvas.shape[2] > 3:
        sub[..., 3] = np.maximum(sub[..., 3], m)


def _blade(canvas, x0, height, curve, width, color):
    h = canvas.shape[0]
    n = max(20, int(height))
    for i in range(n):
        t = i / (n - 1)
        x = x0 + curve * t * t
        y = h - 1 - height * t
        _soft_circle(canvas, x, y, width * (1 - 0.65 * t), color, 1.0, 0.85, wrap=False)


def _draw_segment(canvas, x0, y0, x1, y1, width0, width1, color, alpha=1.0):
    n = max(2, int(math.hypot(x1 - x0, y1 - y0) * 1.5))
    for i in range(n):
        t = i / (n - 1)
        x = x0 + (x1 - x0) * t
        y = y0 + (y1 - y0) * t
        r = width0 + (width1 - width0) * t
        _soft_circle(canvas, x, y, r, color, alpha, hardness=0.6, wrap=False)




def make_ground_textures():
    N = 1024
    base = np.array([0.45, 0.355, 0.255], dtype=np.float64)  # sRGB dirt
    n1 = fbm(N, N, 4, 6, 11)
    n2 = fbm(N, N, 16, 4, 29)
    grain = fbm(N, N, 128, 2, 41)
    col = base[None, None, :] * (0.68 + 0.55 * n1[..., None])
    col = col * (0.88 + 0.24 * n2[..., None])
    col = col * (0.92 + 0.16 * grain[..., None])
    # damp patches
    wet = smoothstep((fbm(N, N, 5, 4, 77) - 0.54) * 7.0) * 0.28
    col *= (1 - wet[..., None] * 0.35)
    # pebbles
    rng = np.random.default_rng(5)
    for _ in range(420):
        x, y = rng.integers(0, N, 2)
        r = rng.uniform(1.0, 4.2)
        v = rng.uniform(0.42, 0.70)
        _soft_circle(col, x, y, r, (v, v * 0.95, v * 0.84), rng.uniform(0.35, 0.8), 0.4)
    # small twigs
    for _ in range(90):
        x, y = rng.uniform(0, N, 2)
        a = rng.uniform(0, math.pi)
        L = rng.uniform(4, 18)
        _draw_segment(col, x, y, x + math.cos(a) * L, y + math.sin(a) * L,
                      rng.uniform(0.5, 1.4), 0.3, (0.18, 0.12, 0.07), 0.7)
    save_image("terrain_dirt", col)
    save_image("terrain_dirt_n", normal_from_height(n1 * 0.6 + n2 * 0.3 + grain * 0.1, 3.2), srgb=False)

    # Packed trail dirt (higher detail, 2048)
    TN = 2048
    tbase = np.array([0.43, 0.335, 0.245])
    a = fbm(TN, TN, 4, 6, 101)
    b = fbm(TN, TN, 14, 5, 131)
    c = fbm(TN, TN, 96, 2, 151)
    col = tbase[None, None, :] * (0.66 + 0.55 * a[..., None])
    col = col * (0.84 + 0.28 * b[..., None]) * (0.88 + 0.24 * c[..., None])
    # damp and dusty patches
    damp = smoothstep((fbm(TN, TN, 6, 4, 161) - 0.55) * 6) * 0.35
    col *= (1 - damp[..., None] * 0.45)
    dust = smoothstep((fbm(TN, TN, 7, 3, 171) - 0.53) * 5) * 0.30
    col = col * (1 - dust[..., None]) + np.array([0.58, 0.50, 0.38])[None, None, :] * dust[..., None]
    # large embedded stones
    rngt = np.random.default_rng(63)
    for _ in range(260):
        x, y = rngt.uniform(0, TN, 2)
        r = rngt.uniform(3.0, 12.0)
        v = rngt.uniform(0.28, 0.66)
        _soft_circle(col, x, y, r, (v, v * 0.94, v * 0.82), rngt.uniform(0.35, 0.8), 0.45)
        _soft_circle(col, x - r * 0.25, y - r * 0.3, r * 0.55, (min(1.0, v * 1.25),) * 3,
                     rngt.uniform(0.12, 0.3), 0.7)
    # gravel speckle
    speck = periodic_noise(TN, TN, 420, 181)
    col *= (0.82 + 0.36 * speck[..., None])
    # scuffs and tire wear
    for _ in range(46):
        x = rngt.uniform(0, TN)
        y = rngt.uniform(0, TN)
        _draw_segment(col, x, y, x + rngt.uniform(-24, 24), y + rngt.uniform(80, 240),
                      rngt.uniform(1.0, 4.0), 0.7, (0.18, 0.13, 0.08), 0.24)
    # Twin MTB tire ruts & braking bumps for unmistakable downhill speed texture
    ux = np.linspace(0, 1, TN)[None, :]
    rut1 = np.exp(-((ux - 0.33) / 0.085) ** 2)
    rut2 = np.exp(-((ux - 0.67) / 0.085) ** 2)
    ruts = (rut1 + rut2)
    col *= (1.0 - 0.24 * ruts[..., None])
    # Fast local-patch pine needles & twigs along trail margins
    for _ in range(240):
        px = int(rngt.uniform(24, TN - 24))
        py = int(rngt.uniform(24, TN - 24))
        ang = rngt.uniform(0, math.pi * 2)
        ln = rngt.uniform(8, 20)
        dx, dy = math.cos(ang), math.sin(ang)
        for step in range(int(ln)):
            ix = int(px + dx * step)
            iy = int(py + dy * step)
            col[iy - 1:iy + 1, ix - 1:ix + 1] = col[iy - 1:iy + 1, ix - 1:ix + 1] * 0.65 + np.array([0.34, 0.22, 0.10]) * 0.35
    save_image("trail", col)
    trail_h = a * 0.42 + b * 0.33 + c * 0.25 - ruts * 0.32
    save_image("trail_n", normal_from_height(trail_h, 4.8), srgb=False)

    # Rock
    rn = fbm(N, N, 5, 6, 211)
    cracks = np.abs(fbm(N, N, 9, 4, 233) - 0.5)
    crack = 1.0 - smoothstep(cracks / 0.035)
    rc = np.array([0.36, 0.345, 0.32])
    col = rc[None, None, :] * (0.62 + 0.62 * rn[..., None])
    col *= (1 - 0.55 * crack[..., None])
    moss = smoothstep((fbm(N, N, 7, 4, 301) - 0.58) * 6.0) * smoothstep((rn - 0.35) * 3)
    col = col * (1 - moss[..., None] * 0.65) + np.array([0.22, 0.27, 0.12]) * moss[..., None]
    # speckles
    sp = periodic_noise(N, N, 220, 313)
    col *= (0.9 + 0.2 * sp[..., None])
    save_image("rock", col)
    save_image("rock_n", normal_from_height(rn * 0.8 + cracks * 0.25, 3.0), srgb=False)


def make_bark():
    N = 512
    n = fbm(N, N, 4, 5, 401)
    # stretch noise vertically
    ny = np.linspace(0, 1, N)
    lines = periodic_noise(N, N, 30, 411)
    lines = np.repeat(lines[:1, :], N, axis=0) * 0.0 + lines
    fine = fbm(N, N, 64, 3, 421)
    bark = np.array([0.33, 0.255, 0.185])
    col = bark[None, None, :] * (0.55 + 0.8 * n[..., None])
    # vertical ridges
    ridge = np.sin((np.arange(N)[None, :] + n * 18) * 0.55) * 0.5 + 0.5
    col *= (0.78 + 0.34 * ridge[..., None])
    col *= (0.9 + 0.2 * fine[..., None])
    save_image("bark", col)
    save_image("bark_n", normal_from_height(n * 0.9 + fine * 0.1, 4.0), srgb=False)

    # Birch bark: pale with dark horizontal lenticels
    b = fbm(N, N, 6, 4, 451)
    col = np.zeros((N, N, 4), dtype=np.float32)
    base = 0.66 + 0.16 * b
    col[..., 0] = base
    col[..., 1] = base * 0.98
    col[..., 2] = base * 0.92
    col[..., 3] = 1.0
    rngb = np.random.default_rng(12)
    yy, xx = np.mgrid[0:N, 0:N]
    for _ in range(150):
        y = rngb.uniform(0, N)
        x = rngb.uniform(0, N)
        w = rngb.uniform(4, 34)
        hgt = rngb.uniform(0.8, 2.4)
        mask = (np.abs(xx - x) < w * 0.5) & (np.abs(yy - y) < hgt)
        col[mask, :3] *= 0.16
    save_image("birch", col)


def make_needles():
    N = 512
    n = fbm(N, N, 8, 5, 501)
    n2 = fbm(N, N, 48, 3, 511)
    col = np.array([0.13, 0.235, 0.105])[None, None, :] * (1.0,)
    col = col * (0.55 + 0.9 * n[..., None]) * (0.78 + 0.4 * n2[..., None])
    # needle streaks
    rng = np.random.default_rng(9)
    for _ in range(1600):
        x, y = rng.uniform(0, N, 2)
        a = rng.uniform(-0.9, 0.9) + math.pi * 0.5
        L = rng.uniform(2, 9)
        c = rng.uniform(0.10, 0.26)
        _draw_segment(col, x, y, x + math.cos(a) * L, y + math.sin(a) * L, 0.7, 0.2,
                      (c * 0.8, c, c * 0.6), 0.55)
    save_image("needles", col)


def make_alpha_textures():
    N = 512
    rng = np.random.default_rng(21)
    # Grass clump
    canvas = _rgba(N, N, (0, 0, 0), 0.0)
    for _ in range(90):
        x0 = rng.uniform(N * 0.08, N * 0.92)
        h = rng.uniform(N * 0.30, N * 0.78)
        curve = rng.uniform(-55, 55)
        w0 = rng.uniform(1.3, 3.4)
        green = rng.uniform(0.26, 0.52)
        _blade(canvas, x0, h, curve, w0, (green * 0.78, green, green * 0.34))
    # a few dry stems
    for _ in range(12):
        x0 = rng.uniform(N * 0.15, N * 0.85)
        h = rng.uniform(N * 0.25, N * 0.55)
        _blade(canvas, x0, h, rng.uniform(-40, 40), rng.uniform(1.0, 2.0),
               (0.42, 0.35, 0.16))
    save_image("foliage_grass", canvas, flip=True)

    # Fern frond
    canvas = _rgba(N, N, (0, 0, 0), 0.0)
    base_x, base_y = N * 0.5, N * 0.98
    for f in range(11):
        ang = -math.pi / 2 + (f - 5) * 0.26 + rng.uniform(-0.08, 0.08)
        L = rng.uniform(N * 0.36, N * 0.66)
        ex = base_x + math.cos(ang) * L
        ey = base_y + math.sin(ang) * L
        _draw_segment(canvas, base_x, base_y, ex, ey, 2.0, 0.7, (0.20, 0.34, 0.10), 0.95)
        for i in range(18):
            t = 0.12 + i * 0.047
            px = base_x + math.cos(ang) * L * t
            py = base_y + math.sin(ang) * L * t
            leaf_len = max(3.5, (1 - t) * 20.0)
            leaf_w = max(1.4, (1 - t) * 5.2)
            g = rng.uniform(0.24, 0.42)
            for s in (-1, 1):
                _ellipse(canvas, px + math.cos(ang + s * 1.15) * leaf_len * 0.55,
                         py + math.sin(ang + s * 1.15) * leaf_len * 0.55,
                         leaf_len * 0.55, leaf_w, ang + s * 1.15,
                         (g * 0.72, g, g * 0.30), 0.95, 0.3)
    save_image("foliage_fern", canvas, flip=True)

    # Birch leaves
    canvas = _rgba(N, N, (0, 0, 0), 0.0)
    for _ in range(16):
        cx = rng.uniform(N * 0.1, N * 0.9)
        cy = rng.uniform(N * 0.05, N * 0.75)
        aa = rng.uniform(-0.9, 0.9)
        for j in range(18):
            t = j / 17
            px = cx + math.cos(aa) * 90 * t + rng.uniform(-8, 8)
            py = cy + math.sin(aa) * 90 * t + rng.uniform(-8, 8)
            r = rng.uniform(3.0, 7.0)
            g = rng.uniform(0.30, 0.52)
            _ellipse(canvas, px, py, r * 1.25, r * 0.62, rng.uniform(0, 3.14),
                     (g * 0.86, g, g * 0.22), 1.0, 0.25)
    save_image("foliage_leaves", canvas, flip=True)

    # Bush clump
    canvas = _rgba(N, N, (0, 0, 0), 0.0)
    for _ in range(230):
        ang = rng.uniform(0, math.pi * 2)
        rad = rng.uniform(0, N * 0.36)
        cx = N * 0.5 + math.cos(ang) * rad
        cy = N * 0.72 + math.sin(ang) * rad * 0.62
        r = rng.uniform(2.5, 7.5)
        g = rng.uniform(0.14, 0.34)
        _ellipse(canvas, cx, cy, r * 1.2, r * 0.7, rng.uniform(0, 3.14),
                 (g * 0.7, g, g * 0.3), rng.uniform(0.75, 1.0), 0.3)
    save_image("foliage_bush", canvas, flip=True)

    # Single leaf (VFX)
    canvas = _rgba(128, 128, (0, 0, 0), 0.0)
    yy, xx = np.mgrid[0:128, 0:128]
    dx = (xx - 64) / 46
    dy = (yy - 64) / 22
    m = 1 - smoothstep((np.sqrt(dx * dx + dy * dy) - 0.55) / 0.45)
    m *= (1 - smoothstep((np.abs(yy - 64) - 2) / 3)) * 0.0 + 1.0
    canvas[..., 0] = 0.42 * m
    canvas[..., 1] = 0.33 * m
    canvas[..., 2] = 0.08 * m
    canvas[..., 3] = m
    # midrib
    canvas[63:66, 20:108, 0:3] = (0.28, 0.22, 0.05)
    save_image("vfx_leaf", canvas, flip=True)


def make_wood_metal():
    N = 512
    rng = np.random.default_rng(33)
    # Planks: 5 horizontal boards
    plank_h = N // 5
    col = np.zeros((N, N, 4), dtype=np.float32)
    col[..., 3] = 1.0
    for p in range(5):
        base = rng.uniform(0.34, 0.46)
        x = np.arange(N)
        y = np.arange(N)
        grain = (fbm(N, N, 6, 4, 601 + p) - 0.5) * 0.16
        rings = np.sin((y[None, :] * 0.22 + grain * 7) * (1 + p * 0.07)) * 0.05
        c = base + grain + rings
        col[p * plank_h:(p + 1) * plank_h, :, 0] = c[p * plank_h:(p + 1) * plank_h, :] * 1.0
        col[p * plank_h:(p + 1) * plank_h, :, 1] = c[p * plank_h:(p + 1) * plank_h, :] * 0.72
        col[p * plank_h:(p + 1) * plank_h, :, 2] = c[p * plank_h:(p + 1) * plank_h, :] * 0.44
        # gap
        g = 2
        col[p * plank_h:p * plank_h + g, :, :3] = 0.05
        col[(p + 1) * plank_h - g:(p + 1) * plank_h, :, :3] = 0.05
    # nail heads
    for p in range(5):
        for _ in range(5):
            cx = rng.uniform(10, N - 10)
            cy = p * plank_h + rng.uniform(8, plank_h - 8)
            _soft_circle(col, cx, cy, 2.5, (0.12, 0.10, 0.07), 1.0, 0.5)
    save_image("wood", col)
    save_image("wood_n", normal_from_height(fbm(N, N, 8, 4, 701), 1.4), srgb=False)

    # Brushed metal
    n = fbm(N, N, 6, 4, 801)
    line = periodic_noise(N, N, 300, 811)
    col = np.zeros((N, N, 4), dtype=np.float32)
    v = 0.24 + 0.10 * n + 0.06 * line
    col[..., 0] = v * 1.02
    col[..., 1] = v
    col[..., 2] = v * 0.96
    col[..., 3] = 1.0
    save_image("metal", col)

    # Bike paint: burnt orange with scratches and clearcoat-like variation
    n1 = fbm(N, N, 4, 5, 901)
    n2 = fbm(N, N, 32, 4, 911)
    col = np.zeros((N, N, 4), dtype=np.float32)
    col[..., 0] = 0.66 + 0.10 * n1 - 0.05 * n2
    col[..., 1] = 0.14 + 0.05 * n1 - 0.02 * n2
    col[..., 2] = 0.05 + 0.02 * n1
    col[..., 3] = 1.0
    # dust film
    dust = smoothstep((fbm(N, N, 8, 4, 921) - 0.55) * 5)
    col[..., 0] = col[..., 0] * (1 - dust * 0.35) + 0.34 * dust * 0.35
    col[..., 1] = col[..., 1] * (1 - dust * 0.35) + 0.28 * dust * 0.35
    col[..., 2] = col[..., 2] * (1 - dust * 0.35) + 0.22 * dust * 0.35
    # scratches
    rng2 = np.random.default_rng(44)
    for _ in range(80):
        x, y = rng2.uniform(0, N, 2)
        a = rng2.uniform(-0.4, 0.4)
        L = rng2.uniform(2, 22)
        _draw_segment(col, x, y, x + math.cos(a) * L, y + math.sin(a) * L, 0.7, 0.2,
                      (0.55, 0.52, 0.48), 0.65)
    save_image("bike_paint", col)

    # Rubber tire
    n = fbm(N, N, 20, 3, 1001)
    col = np.zeros((N, N, 4), dtype=np.float32)
    v = 0.035 + 0.03 * n
    col[..., 0] = v
    col[..., 1] = v
    col[..., 2] = v * 1.03
    col[..., 3] = 1.0
    # knobby blocks
    for y in range(0, N, 36):
        for x in range(0, N, 28):
            cx = x + (14 if (y // 36) % 2 else 0)
            col[y:y + 16, x:x + 20, :3] *= 1.8
    save_image("rubber", col)

    # Glove leather
    n = fbm(N, N, 10, 5, 1101)
    col = np.zeros((N, N, 4), dtype=np.float32)
    col[..., 0] = 0.07 + 0.035 * n
    col[..., 1] = 0.065 + 0.03 * n
    col[..., 2] = 0.06 + 0.025 * n
    col[..., 3] = 1.0
    # stitching
    for i in range(0, N, 6):
        col[i:i + 1, :, :3] = (0.22, 0.16, 0.10)
    save_image("glove", col)


def make_vfx():
    N = 256
    yy, xx = np.mgrid[0:N, 0:N]
    dx = (xx - N / 2) / (N / 2)
    dy = (yy - N / 2) / (N / 2)
    r = np.sqrt(dx * dx + dy * dy)
    n = fbm(N, N, 6, 5, 1201)
    n2 = fbm(N, N, 20, 4, 1211)
    m = (1 - smoothstep((r - 0.35) / 0.55)) * (0.35 + 0.9 * n) * (0.7 + 0.5 * n2)
    m = clamp01(m)
    dust = np.zeros((N, N, 4), dtype=np.float32)
    dust[..., 0] = 0.62 * m
    dust[..., 1] = 0.52 * m
    dust[..., 2] = 0.38 * m
    dust[..., 3] = m
    save_image("vfx_dust", dust)

    m2 = (1 - smoothstep((r - 0.2) / 0.7)) * (0.4 + 0.9 * n2)
    mud = np.zeros((N, N, 4), dtype=np.float32)
    mud[..., 0] = 0.18 * m2
    mud[..., 1] = 0.12 * m2
    mud[..., 2] = 0.07 * m2
    mud[..., 3] = clamp01(m2)
    save_image("vfx_mud", mud)

    # Motion streak: horizontal soft line
    streak = np.zeros((N, N, 4), dtype=np.float32)
    yy2, xx2 = np.mgrid[0:N, 0:N]
    sx = (xx2 - N / 2) / (N / 2)
    sy = (yy2 - N / 2) / (N / 2)
    m3 = np.exp(-(sy * sy) / 0.0025) * (1 - smoothstep((np.abs(sx) - 0.1) / 0.9))
    streak[..., 0] = 0.9 * m3
    streak[..., 1] = 0.92 * m3
    streak[..., 2] = 1.0 * m3
    streak[..., 3] = m3 * 0.75
    save_image("vfx_streak", streak)

    # Confetti
    conf = np.zeros((N, N, 4), dtype=np.float32)
    rng = np.random.default_rng(66)
    for _ in range(36):
        cx, cy = rng.uniform(30, N - 30, 2)
        w = rng.uniform(6, 16)
        h = rng.uniform(3, 7)
        a = rng.uniform(0, math.pi)
        c = rng.uniform(0.5, 1.0)
        col = (c, rng.uniform(0.3, 0.9), rng.uniform(0.1, 0.5))
        for t in np.linspace(-1, 1, 8):
            x = cx + math.cos(a) * w * t
            y = cy + math.sin(a) * w * t
            _soft_circle(conf, x, y, h, col, 1.0, 0.6, wrap=False)
    save_image("vfx_confetti", conf)

    # Sun glow sprite
    s = 256
    yy, xx = np.mgrid[0:s, 0:s]
    dx = (xx - s / 2) / (s / 2)
    dy = (yy - s / 2) / (s / 2)
    r = np.sqrt(dx * dx + dy * dy)
    m = np.exp(-(r * r) / 0.02) + 0.35 * np.exp(-(r * r) / 0.25)
    m = clamp01(m)
    glow = np.zeros((s, s, 4), dtype=np.float32)
    glow[..., 0] = m
    glow[..., 1] = m * 0.86
    glow[..., 2] = m * 0.62
    glow[..., 3] = m
    save_image("vfx_glow", glow)


def make_ui_textures():
    # Subtle dark panel with orange border, for in-world UI cards.
    w, h = 512, 256
    n = fbm(w, h, 8, 4, 1301)
    arr = np.zeros((h, w, 4), dtype=np.float32)
    arr[..., 0] = 0.035 + 0.02 * n
    arr[..., 1] = 0.045 + 0.02 * n
    arr[..., 2] = 0.045 + 0.02 * n
    arr[..., 3] = 1.0
    border = 3
    arr[:border, :, :3] = (0.85, 0.38, 0.06)
    arr[-border:, :, :3] = (0.85, 0.38, 0.06)
    arr[:, :border, :3] = (0.85, 0.38, 0.06)
    arr[:, -border:, :3] = (0.85, 0.38, 0.06)
    # corner cuts
    for i in range(14):
        arr[i, i, :3] = arr[0, 0, :3]
    save_image("ui_panel", arr)

    # Radial vignette / lens overlay
    n = fbm(512, 512, 8, 4, 1401)
    yy, xx = np.mgrid[0:512, 0:512]
    dx = (xx - 256) / 256
    dy = (yy - 256) / 256
    r = np.sqrt(dx * dx + dy * dy)
    v = smoothstep((r - 0.45) / 0.55) * 0.72
    arr = np.zeros((512, 512, 4), dtype=np.float32)
    arr[..., 0] = 0.02
    arr[..., 1] = 0.025
    arr[..., 2] = 0.03
    arr[..., 3] = v
    # dust specks on the lens
    rng = np.random.default_rng(77)
    for _ in range(70):
        x, y = rng.uniform(0, 512, 2)
        rad = rng.uniform(0.5, 2.8)
        _soft_circle(arr, x, y, rad, (0.08, 0.07, 0.06), rng.uniform(0.05, 0.2), 0.6)
    save_image("ui_vignette", arr)

    # radial speed streaks (transparent centre, white streaks at the edges)
    sN = 1024
    yy, xx = np.mgrid[0:sN, 0:sN]
    dx = (xx - sN / 2) / (sN / 2)
    dy = (yy - sN / 2) / (sN / 2)
    rr = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx)
    speed = np.zeros((sN, sN, 4), dtype=np.float32)
    rng = np.random.default_rng(88)
    for _ in range(220):
        a0 = rng.uniform(0, math.pi * 2)
        w = rng.uniform(0.0006, 0.0028)
        r0 = rng.uniform(0.18, 0.55)
        r1 = rng.uniform(0.85, 1.35)
        da = np.abs((ang - a0 + math.pi) % (math.pi * 2) - math.pi)
        streak = (da < w) & (rr > r0) & (rr < r1)
        fade = np.clip((rr - r0) / max(0.2, r1 - r0), 0, 1)
        a = np.where(streak, fade * 0.75, 0)
        speed[..., 0] = np.maximum(speed[..., 0], a)
        speed[..., 1] = np.maximum(speed[..., 1], a)
        speed[..., 2] = np.maximum(speed[..., 2], a)
        speed[..., 3] = np.maximum(speed[..., 3], a)
    save_image("ui_speed", speed)


def main():
    make_ground_textures()
    make_bark()
    make_needles()
    make_alpha_textures()
    make_wood_metal()
    make_vfx()
    make_ui_textures()
    print("TEXTURES_DONE")


if __name__ == "__main__":
    main()
