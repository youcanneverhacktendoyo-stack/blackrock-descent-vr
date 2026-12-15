"""Generate a golden-hour alpine equirectangular sky in Blender's image API."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import math
import numpy as np
from common import save_image, fbm, smoothstep, clamp01, periodic_noise

W, H = 4096, 2048
SUN_AZ = math.radians(34.0)
SUN_EL = math.radians(22.0)
sun = np.array([math.sin(SUN_AZ) * math.cos(SUN_EL), math.sin(SUN_EL),
                -math.cos(SUN_AZ) * math.cos(SUN_EL)])
sun = sun / np.linalg.norm(sun)


def main():
    u = (np.arange(W) + 0.5) / W
    v = (np.arange(H) + 0.5) / H
    uu, vv = np.meshgrid(u, v)
    az = (uu - 0.5) * 2 * math.pi
    el = (vv - 0.5) * math.pi
    ce = np.cos(el)
    dirx = np.sin(az) * ce
    diry = np.sin(el)
    dirz = -np.cos(az) * ce
    cosang = dirx * sun[0] + diry * sun[1] + dirz * sun[2]

    # base gradient
    zenith = np.array([0.075, 0.18, 0.38])
    mid = np.array([0.34, 0.50, 0.66])
    horizon = np.array([0.92, 0.58, 0.33])
    below = np.array([0.10, 0.09, 0.075])
    e = clamp01((diry + 0.05) / 0.9)
    sky = mid[None, None, :] * (1 - e[..., None]) + zenith[None, None, :] * e[..., None]
    hz = smoothstep((0.30 - diry) / 0.30) * smoothstep((diry + 0.12) / 0.12)
    sky = sky * (1 - hz[..., None]) + horizon[None, None, :] * hz[..., None]
    ground_mask = smoothstep((-diry - 0.015) / 0.06)
    sky = sky * (1 - ground_mask[..., None]) + below[None, None, :] * ground_mask[..., None]

    # clouds
    n1 = fbm(W, H, 6, 6, 21)
    n2 = fbm(W, H, 24, 4, 47)
    cloud = smoothstep((n1 * 0.72 + n2 * 0.28 - 0.47) * 4.2)
    band = smoothstep((diry - 0.025) / 0.05) * (1 - smoothstep((diry - 0.40) / 0.18))
    cloud *= band
    cloud_col = np.array([0.99, 0.88, 0.75])
    shade = np.array([0.42, 0.40, 0.47])
    lit = clamp01(0.42 + 0.62 * pow(np.maximum(cosang, 0), 2))
    ccol = shade[None, None, :] * (1 - lit[..., None] * 0.45) + cloud_col[None, None, :] * (lit[..., None] * 0.8)
    sky = sky * (1 - cloud[..., None] * 0.78) + ccol * cloud[..., None] * 0.78

    # sun glow and disk
    glow = np.power(np.maximum(cosang, 0), 180.0) * 1.4 + np.power(np.maximum(cosang, 0), 10.0) * 0.32
    disk = smoothstep((cosang - 0.99975) / 0.00015)
    sky += np.array([1.0, 0.72, 0.38])[None, None, :] * glow[..., None]
    sky = sky * (1 - disk[..., None]) + np.array([1.0, 0.94, 0.80])[None, None, :] * disk[..., None]

    # deep hazy valley below the horizon (prevents a flat grey band)
    below = smoothstep((-diry - 0.002) / 0.05)
    t = clamp01(-diry / 0.7)
    valley = np.array([0.36, 0.38, 0.42])[None, None, :] * (1 - t[..., None]) + np.array([0.13, 0.17, 0.19])[None, None, :] * t[..., None]
    sky = sky * (1 - below[..., None] * 0.90) + valley * (below[..., None] * 0.90)

    # distant mountain ridges, layered for depth
    def ridge_noise(seed, freq, octaves=4):
        out = np.zeros(W)
        amp = 1.0
        norm = 0.0
        for o in range(octaves):
            out += periodic_noise(W, 1, freq * (2 ** o), seed + o * 13)[0] * amp
            norm += amp
            amp *= 0.55
        return out / norm

    def ridge(seed, base, amp, color, haze, snow_thresh=0.0):
        prof = base + amp * (ridge_noise(seed, 5) * 0.60 + ridge_noise(seed + 3, 13) * 0.28 +
                             ridge_noise(seed + 7, 29) * 0.12)
        prof = prof[None, :]
        # Extend all the way down below horizon so there is NEVER a floating gap!
        mask = 1.0 - smoothstep((el - prof) / 0.0035)
        # Soft atmospheric valley mist at lower elevations
        mist = 1.0 - smoothstep((el - (base - 0.04)) / 0.14)
        c = np.array(color)[None, None, :]
        # Subtle snow-dusted sunlit upper ridges
        if snow_thresh > 0.0:
            snow = smoothstep((el - (base + amp * snow_thresh)) / 0.025) * clamp01(0.4 + 0.6 * np.maximum(cosang, 0))
            snow_col = np.array([0.86, 0.80, 0.74])[None, None, :]
            c = c * (1.0 - snow[..., None] * 0.65) + snow_col * (snow[..., None] * 0.65)
        hc = np.array([0.74, 0.56, 0.42])[None, None, :]
        h_amt = clamp01(haze + mist * 0.55)
        cc = c * (1.0 - h_amt[..., None]) + hc * h_amt[..., None]
        return mask[..., None], cc

    glacier = ridge(77, math.radians(6.8), math.radians(8.2), (0.32, 0.38, 0.50), 0.56, snow_thresh=0.45)
    far = ridge(101, math.radians(4.5), math.radians(6.5), (0.22, 0.28, 0.38), 0.46, snow_thresh=0.62)
    mid = ridge(202, math.radians(1.5), math.radians(5.2), (0.14, 0.20, 0.24), 0.32, snow_thresh=0.78)
    near = ridge(303, math.radians(-1.5), math.radians(3.8), (0.08, 0.13, 0.12), 0.18, snow_thresh=0.0)
    for mask, color in (glacier, far, mid, near):
        sky = sky * (1.0 - mask) + color * mask
    for rr in (747, 900, 1024, 1300):
        print("FINAL", rr, "sky", [round(float(x),3) for x in sky[rr,100]], "below", float(below[rr,100]), "valley", [round(float(x),3) for x in valley[rr,100]])
    print("RANGE", float(np.nanmin(sky)), float(np.nanmax(sky)), bool(np.isnan(sky).any()))
    # horizon glow spill
    sky += np.array([0.95, 0.55, 0.30])[None, None, :] * (hz * 0.10)[..., None]

    save_image("sky", np.clip(sky, 0, 1), flip=False)
    print("SKY_DONE")


if __name__ == "__main__":
    main()
