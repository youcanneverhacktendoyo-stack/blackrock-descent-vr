"""Generate high-resolution (2048x2048 & 1024x1024) anti-mosaic PBR textures & normal maps."""
import os
import bpy
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEXDIR = os.path.join(ROOT, "app", "assets", "textures")


def tileable_noise(size, freqs, weights, seed=1):
    rng = np.random.default_rng(seed)
    acc = np.zeros((size, size), dtype=np.float32)
    y, x = np.mgrid[0:size, 0:size].astype(np.float32) / size
    for f, w in zip(freqs, weights):
        grid = rng.random((f, f), dtype=np.float32)
        gx = x * f
        gy = y * f
        x0 = np.floor(gx).astype(np.int32) % f
        y0 = np.floor(gy).astype(np.int32) % f
        x1 = (x0 + 1) % f
        y1 = (y0 + 1) % f
        fx = gx - np.floor(gx)
        fy = gy - np.floor(gy)
        sx = fx * fx * (3.0 - 2.0 * fx)
        sy = fy * fy * (3.0 - 2.0 * fy)
        v00 = grid[y0, x0]
        v10 = grid[y0, x1]
        v01 = grid[y1, x0]
        v11 = grid[y1, x1]
        v0 = v00 * (1.0 - sx) + v10 * sx
        v1 = v01 * (1.0 - sx) + v11 * sx
        acc += (v0 * (1.0 - sy) + v1 * sy) * w
    acc -= acc.min()
    mx = acc.max()
    if mx > 1e-6:
        acc /= mx
    return acc


def height_to_normal(h, strength=3.5):
    dx = (np.roll(h, -1, axis=1) - np.roll(h, 1, axis=1)) * strength
    dy = (np.roll(h, -1, axis=0) - np.roll(h, 1, axis=0)) * strength
    nz = np.ones_like(h, dtype=np.float32)
    inv = 1.0 / np.sqrt(dx * dx + dy * dy + nz * nz + 1e-8)
    nx = (-dx * inv) * 0.5 + 0.5
    ny = (-dy * inv) * 0.5 + 0.5
    nz = (nz * inv) * 0.5 + 0.5
    out = np.stack([nx, ny, nz, np.ones_like(h)], axis=-1)
    return np.clip(out, 0.0, 1.0)


def save_rgba(path, rgba):
    h, w, _ = rgba.shape
    img = bpy.data.images.new(os.path.basename(path), width=w, height=h, alpha=True)
    # Blender expects flat bottom-to-top float32 RGBA
    img.pixels.foreach_set(rgba[::-1].astype(np.float32).ravel())
    img.filepath_raw = path
    img.file_format = "PNG"
    img.save()
    bpy.data.images.remove(img)
    print(f"Saved {path} ({w}x{h})")


def gen_trail_2k():
    N = 2048
    n_macro = tileable_noise(N, [4, 8, 16, 32], [0.45, 0.30, 0.17, 0.08], seed=101)
    n_micro = tileable_noise(N, [64, 128, 256, 512], [0.38, 0.30, 0.20, 0.12], seed=202)
    pebbles = tileable_noise(N, [96, 192, 384], [0.45, 0.35, 0.20], seed=303)
    peb_mask = np.clip((pebbles - 0.68) * 5.2, 0.0, 1.0)

    # Tire ruts running along V (y) with organic wobble
    y, x = np.mgrid[0:N, 0:N].astype(np.float32) / N
    wob = 0.025 * np.sin(y * 2.0 * np.pi * 2.0) + 0.012 * (n_macro - 0.5)
    rut1 = np.exp(-(((x - 0.35 + wob) / 0.095) ** 2))
    rut2 = np.exp(-(((x - 0.65 - wob) / 0.095) ** 2))
    ruts = np.clip(rut1 + rut2, 0.0, 1.0)

    # Rich packed alpine dirt palette (warm loamy dark earth in ruts, lighter gravel shoulders)
    base_r = 0.32 + 0.15 * n_macro + 0.10 * n_micro - 0.08 * ruts
    base_g = 0.24 + 0.11 * n_macro + 0.08 * n_micro - 0.06 * ruts
    base_b = 0.17 + 0.08 * n_macro + 0.06 * n_micro - 0.04 * ruts

    # Embed sharp gray/tan granite pebbles
    r = base_r * (1.0 - peb_mask * 0.65) + (0.50 + 0.15 * n_micro) * (peb_mask * 0.65)
    g = base_g * (1.0 - peb_mask * 0.65) + (0.47 + 0.14 * n_micro) * (peb_mask * 0.65)
    b = base_b * (1.0 - peb_mask * 0.65) + (0.43 + 0.13 * n_micro) * (peb_mask * 0.65)

    rgba = np.stack([np.clip(r, 0, 1), np.clip(g, 0, 1), np.clip(b, 0, 1), np.ones((N, N), dtype=np.float32)], axis=-1)
    save_rgba(os.path.join(TEXDIR, "trail.png"), rgba)

    height = n_macro * 0.35 + n_micro * 0.40 + peb_mask * 0.35 - ruts * 0.25
    save_rgba(os.path.join(TEXDIR, "trail_n.png"), height_to_normal(height, strength=7.5))


def gen_terrain_2k():
    N = 2048
    n_macro = tileable_noise(N, [4, 8, 16, 32], [0.42, 0.28, 0.18, 0.12], seed=404)
    n_micro = tileable_noise(N, [64, 128, 256, 512], [0.36, 0.30, 0.20, 0.14], seed=505)
    moss = np.clip((tileable_noise(N, [12, 24, 48], [0.5, 0.3, 0.2], seed=606) - 0.42) * 2.4, 0.0, 1.0)
    needles = np.clip((tileable_noise(N, [160, 320], [0.6, 0.4], seed=707) - 0.58) * 3.5, 0.0, 1.0)

    # Neutral high-detail forest floor (tinted by vertex biome colors in worldgen!)
    val = 0.58 + 0.24 * n_macro + 0.22 * (n_micro - 0.5)
    r = val * (0.98 - 0.08 * moss) + 0.08 * needles
    g = val * (0.96 + 0.06 * moss) + 0.03 * needles
    b = val * (0.90 - 0.06 * moss) - 0.02 * needles

    rgba = np.stack([np.clip(r, 0, 1), np.clip(g, 0, 1), np.clip(b, 0, 1), np.ones((N, N), dtype=np.float32)], axis=-1)
    save_rgba(os.path.join(TEXDIR, "terrain_dirt.png"), rgba)

    height = n_macro * 0.40 + n_micro * 0.45 + needles * 0.15
    save_rgba(os.path.join(TEXDIR, "terrain_dirt_n.png"), height_to_normal(height, strength=6.5))


def gen_rock_1k():
    N = 1024
    y, x = np.mgrid[0:N, 0:N].astype(np.float32) / N
    n1 = tileable_noise(N, [6, 12, 24, 48], [0.42, 0.28, 0.18, 0.12], seed=808)
    n2 = tileable_noise(N, [96, 192, 384], [0.45, 0.35, 0.20], seed=909)
    strata = 0.5 + 0.5 * np.sin((y * 10.0 + n1 * 1.8) * 2.0 * np.pi)
    crack = np.abs(tileable_noise(N, [16, 32, 64], [0.5, 0.3, 0.2], seed=955) - 0.5) * 2.0
    crack_mask = np.clip((0.14 - crack) * 8.0, 0.0, 1.0)

    v = 0.36 + 0.18 * n1 + 0.14 * n2 + 0.08 * strata - 0.24 * crack_mask
    r = v * 0.98
    g = v * 0.96
    b = v * 0.93
    rgba = np.stack([np.clip(r, 0, 1), np.clip(g, 0, 1), np.clip(b, 0, 1), np.ones((N, N), dtype=np.float32)], axis=-1)
    save_rgba(os.path.join(TEXDIR, "rock.png"), rgba)

    height = n1 * 0.40 + n2 * 0.35 + strata * 0.20 - crack_mask * 0.45
    save_rgba(os.path.join(TEXDIR, "rock_n.png"), height_to_normal(height, strength=8.0))


def gen_bark_1k():
    N = 1024
    # Deep vertical Douglas-fir bark furrows
    n_x = tileable_noise(N, [24, 48, 96, 192], [0.45, 0.28, 0.17, 0.10], seed=111)
    # Stretch vertically by taking 1D-biased blend
    y, x = np.mgrid[0:N, 0:N].astype(np.float32) / N
    furrow = 0.5 + 0.5 * np.sin((x * 18.0 + n_x * 1.4) * 2.0 * np.pi)
    detail = tileable_noise(N, [64, 128, 256], [0.45, 0.35, 0.20], seed=222)
    v = 0.16 + 0.18 * furrow + 0.10 * detail
    r = v * 1.08
    g = v * 0.84
    b = v * 0.66
    rgba = np.stack([np.clip(r, 0, 1), np.clip(g, 0, 1), np.clip(b, 0, 1), np.ones((N, N), dtype=np.float32)], axis=-1)
    save_rgba(os.path.join(TEXDIR, "bark.png"), rgba)
    save_rgba(os.path.join(TEXDIR, "bark_n.png"), height_to_normal(furrow * 0.65 + detail * 0.35, strength=9.0))


gen_trail_2k()
gen_terrain_2k()
gen_rock_1k()
gen_bark_1k()
print("All HQ anti-mosaic PBR textures generated!")
