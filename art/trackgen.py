"""Track spline, surface sampling, and binary course data for Blackrock Descent."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import math
import json
import struct
import numpy as np
from common import DATADIR

# Control points: x (right), y (up), z (downhill, negative).
CONTROL = [
    (0, 200, 0),
    (0, 196, -42),
    (-26, 184, -110),
    (18, 173, -195),
    (66, 166, -285),
    (84, 158, -370),
    (22, 149, -450),
    (-54, 141, -525),
    (-78, 132, -605),
    (-12, 123, -685),
    (68, 114, -765),
    (92, 102, -850),
    (46, 86, -935),
    (-18, 68, -1015),
    (-76, 54, -1095),
    (-90, 44, -1185),
    (-36, 33, -1275),
    (32, 22, -1365),
    (74, 10, -1455),
    (48, -4, -1545),
    (0, -24, -1635),
]

JUMPS_F = [
    # start, lip, landing, lip height, launch angle deg
    (0.165, 0.172, 0.180, 1.35, 18.0),
    (0.205, 0.212, 0.221, 1.55, 19.5),
    (0.270, 0.277, 0.286, 1.45, 18.5),
    (0.376, 0.383, 0.392, 1.85, 21.0),
    (0.432, 0.439, 0.449, 1.65, 19.5),
    (0.562, 0.569, 0.582, 2.35, 24.0),
    (0.708, 0.715, 0.726, 1.55, 19.0),
    (0.812, 0.819, 0.829, 1.60, 19.5),
    (0.854, 0.861, 0.872, 1.95, 22.0),
    (0.930, 0.937, 0.948, 1.50, 18.5),
]
CHECKPOINTS_F = [0.255, 0.495, 0.700, 0.882]
ROCK_GARDENS_F = [(0.118, 0.152), (0.348, 0.370), (0.460, 0.492), (0.768, 0.802)]
WALLRIDE_F = (0.635, 0.680)
BRIDGE_F = (0.302, 0.334)
LOGROP_F = (0.608, 0.622)
START_LINE_S = 14.0
FINISH_F = 0.965

F_START = 1
F_FINISH = 2
F_CP = 4
F_JUMP = 8
F_LIP = 16
F_ROCK = 32
F_WALL = 64
F_BRIDGE = 128
F_LOGDROP = 256


def catmull(p0, p1, p2, p3, t):
    t2 = t * t
    t3 = t2 * t
    return 0.5 * ((2 * p1) + (-p0 + p2) * t +
                  (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 +
                  (-p0 + 3 * p1 - 3 * p2 + p3) * t3)


def build_polyline():
    pts = []
    n = len(CONTROL)
    for i in range(n - 1):
        p0 = np.array(CONTROL[max(0, i - 1)], dtype=np.float64)
        p1 = np.array(CONTROL[i], dtype=np.float64)
        p2 = np.array(CONTROL[i + 1], dtype=np.float64)
        p3 = np.array(CONTROL[min(n - 1, i + 2)], dtype=np.float64)
        steps = 160
        for k in range(steps):
            t = k / steps
            pts.append(catmull(p0, p1, p2, p3, t))
    pts.append(np.array(CONTROL[-1], dtype=np.float64))
    return np.array(pts)


def resample(pts, step=0.5):
    d = np.linalg.norm(np.diff(pts, axis=0), axis=1)
    cum = np.concatenate([[0], np.cumsum(d)])
    total = cum[-1]
    ss = np.arange(0, total, step)
    out = np.zeros((len(ss), 3), dtype=np.float64)
    for i, s in enumerate(ss):
        j = np.searchsorted(cum, s) - 1
        j = max(0, min(len(pts) - 2, j))
        seg = max(1e-9, cum[j + 1] - cum[j])
        t = (s - cum[j]) / seg
        out[i] = pts[j] * (1 - t) + pts[j + 1] * t
    return out, ss, total


def moving_average(a, window):
    if window <= 1:
        return a
    k = np.ones(window) / window
    pad = window // 2
    ap = np.pad(a, (pad, window - 1 - pad), mode="edge")
    return np.convolve(ap, k, mode="valid")


class Track:
    def __init__(self):
        poly = build_polyline()
        pts, ss, total = resample(poly, 0.5)
        self.total = float(total)
        self.ds = 0.5
        self.s = ss.astype(np.float32)
        pos = pts
        # tangents
        tan = np.zeros_like(pos)
        tan[1:-1] = pos[2:] - pos[:-2]
        tan[0] = pos[1] - pos[0]
        tan[-1] = pos[-1] - pos[-2]
        tan /= np.linalg.norm(tan, axis=1, keepdims=True) + 1e-9
        self.pos = pos
        self.tan = tan
        up_world = np.array([0.0, 1.0, 0.0])
        right = np.cross(tan, up_world)
        right /= np.linalg.norm(right, axis=1, keepdims=True) + 1e-9
        self.right = right

        # yaw curvature and bank
        yaw = np.arctan2(-tan[:, 0], -tan[:, 2])
        dyaw = np.diff(yaw, prepend=yaw[0])
        dyaw = (dyaw + math.pi) % (2 * math.pi) - math.pi
        curv = moving_average(dyaw / self.ds, 41)
        self.curv = curv
        bank = np.clip(curv * 23.0, -0.58, 0.58)
        self.bank = moving_average(bank, 25)

        # features
        self.jumps = []
        for jf in JUMPS_F:
            self.jumps.append({
                "sStart": jf[0] * total,
                "sLip": jf[1] * total,
                "sLand": jf[2] * total,
                "lipHeight": jf[3],
                "angle": math.radians(jf[4]),
                "sEnd": min(total, jf[2] * total + 15),
            })
        self.checkpoints = [f * total for f in CHECKPOINTS_F]
        self.startS = START_LINE_S
        self.finishS = FINISH_F * total
        self.wallride = (WALLRIDE_F[0] * total, WALLRIDE_F[1] * total)
        self.bridge = (BRIDGE_F[0] * total, BRIDGE_F[1] * total)
        self.logdrop = (LOGROP_F[0] * total, LOGROP_F[1] * total)
        self.rockgardens = [(a * total, b * total) for a, b in ROCK_GARDENS_F]

        # per-sample width, ramp, flags
        n = len(self.s)
        width = 5.4 + 1.2 * np.sin(self.s * 0.047 + 1.1) + 0.7 * np.sin(self.s * 0.013 + 0.4)
        width = np.clip(width, 4.3, 8.2)
        taper_in = np.clip(self.s / 35.0, 0, 1)
        width = np.maximum(width, 9.0 * (1 - taper_in) + width * taper_in)
        finish_widen = np.clip((self.s - (self.finishS - 70.0)) / 70.0, 0, 1)
        finish_widen = finish_widen * finish_widen * (3 - 2 * finish_widen)
        width = width + 4.2 * finish_widen
        self.width = width

        ramp = np.zeros(n)
        flags = np.zeros(n, dtype=np.uint32)
        cp_index = np.full(n, -1.0, dtype=np.float32)
        # ramps and jump flags
        for ji, j in enumerate(self.jumps):
            a, lip, land = j["sStart"], j["sLip"], j["sLand"]
            m = (self.s >= a) & (self.s <= lip)
            t = (self.s[m] - a) / max(lip - a, 1e-6)
            ramp[m] = j["lipHeight"] * (t * t)
            flags[m] |= F_JUMP | ((ji + 1) << 16)
            m2 = (self.s >= lip) & (self.s <= lip + 2.0)
            t2 = (self.s[m2] - lip) / 2.0
            ramp[m2] = j["lipHeight"] * (1 - t2)
            lipm = np.abs(self.s - lip) <= 1.0
            flags[lipm] |= F_LIP | ((ji + 1) << 16)
            # landing table: gentle ramp up then down
            lm = (self.s > land - 6) & (self.s < land + 10)
            lt = np.clip((self.s[lm] - (land - 6)) / 16.0, 0, 1)
            ramp[lm] += j["lipHeight"] * 0.35 * np.sin(lt * math.pi)
            # widen jump approach
            width[lm] = np.maximum(width[lm], 6.4)
        # rock gardens
        for a, b in self.rockgardens:
            m = (self.s >= a) & (self.s <= b)
            flags[m] |= F_ROCK
            width[m] = np.maximum(width[m], 6.0)
        # wallride
        a, b = self.wallride
        m = (self.s >= a) & (self.s <= b)
        flags[m] |= F_WALL
        t = np.clip((self.s[m] - a) / max(b - a, 1e-6), 0, 1)
        self.bank[m] += 0.46 * np.sin(t * math.pi)
        # sculpted pump rollers (Zone 1 & Zone 3 flow rhythm sections)
        for ra, rb, amp in ((115.0, 215.0, 0.72), (1320.0, 1410.0, 0.78)):
            rm = (self.s >= ra) & (self.s <= rb)
            rt = (self.s[rm] - ra) / max(rb - ra, 1e-6)
            env = np.sin(rt * math.pi)
            ramp[rm] += amp * env * np.sin(rt * 4.0 * 2.0 * math.pi)
        # bridge
        a, b = self.bridge
        m = (self.s >= a) & (self.s <= b)
        flags[m] |= F_BRIDGE
        # log drop
        a, b = self.logdrop
        m = (self.s >= a) & (self.s <= b)
        flags[m] |= F_LOGDROP
        # start/finish/checkpoints
        flags[self.s < self.startS] |= F_START
        flags[self.s >= self.finishS] |= F_FINISH
        for i, cs in enumerate(self.checkpoints):
            m = np.abs(self.s - cs) <= 2.0
            flags[m] |= F_CP
            cp_index[m] = i + 1
        self.ramp = ramp
        self.flags = flags
        self.cpIndex = cp_index

        # banked normal
        upw = np.tile(up_world, (n, 1))
        normal = upw - right * np.tan(self.bank)[:, None]
        self.normal = normal / (np.linalg.norm(normal, axis=1, keepdims=True) + 1e-9)

    def sample(self, s):
        s = max(0.0, min(self.total - 0.001, s))
        i = int(s / self.ds)
        i = min(i, len(self.s) - 2)
        t = (s - self.s[i]) / self.ds
        pos = self.pos[i] * (1 - t) + self.pos[i + 1] * t
        tan = self.tan[i] * (1 - t) + self.tan[i + 1] * t
        tan /= np.linalg.norm(tan) + 1e-9
        right = self.right[i] * (1 - t) + self.right[i + 1] * t
        right /= np.linalg.norm(right) + 1e-9
        normal = self.normal[i] * (1 - t) + self.normal[i + 1] * t
        normal /= np.linalg.norm(normal) + 1e-9
        width = self.width[i] * (1 - t) + self.width[i + 1] * t
        bank = self.bank[i] * (1 - t) + self.bank[i + 1] * t
        ramp = self.ramp[i] * (1 - t) + self.ramp[i + 1] * t
        return {
            "s": s, "pos": pos, "tan": tan, "right": right, "normal": normal,
            "width": width, "bank": bank, "ramp": ramp,
            "flags": int(self.flags[i]), "cp": int(self.cpIndex[i]),
        }

    def surface_height(self, s, lat):
        smp = self.sample(s)
        return smp["pos"][1] + lat * math.tan(smp["bank"]) + smp["ramp"]

    def point(self, s, lat=0.0, lift=0.0):
        smp = self.sample(s)
        p = smp["pos"] + smp["right"] * lat
        p = p + np.array([0.0, 1.0, 0.0]) * (lat * math.tan(smp["bank"]) + smp["ramp"] + lift)
        return p

    def yaw(self, s):
        t = self.sample(s)["tan"]
        return math.atan2(-t[0], -t[2])

    def write_bin(self, path=None):
        path = path or os.path.join(DATADIR, "track.bin")
        n = len(self.s)
        with open(path, "wb") as f:
            f.write(struct.pack("<4sIIIIffI", b"TRK1", 1, n, len(self.jumps),
                                len(self.checkpoints), float(self.total),
                                float(self.pos[0][1]), 0))
            for i in range(n):
                p = self.pos[i]
                t = self.tan[i]
                r = self.right[i]
                u = self.normal[i]
                f.write(struct.pack("<16fIf",
                                    float(self.s[i]),
                                    p[0], p[1], p[2],
                                    t[0], t[1], t[2],
                                    r[0], r[1], r[2],
                                    u[0], u[1], u[2],
                                    float(self.width[i]),
                                    float(self.bank[i]),
                                    float(self.ramp[i]),
                                    int(self.flags[i]),
                                    float(self.cpIndex[i])))
            for j in self.jumps:
                f.write(struct.pack("<ffffffII", j["sStart"], j["sLip"], j["sLand"],
                                    j["lipHeight"], j["angle"], 0.0, 0, 0))
            for cs in self.checkpoints:
                f.write(struct.pack("<fI", float(cs), 0))
        meta = {
            "total": self.total,
            "start": self.startS,
            "finish": self.finishS,
            "jumps": self.jumps,
            "checkpoints": self.checkpoints,
            "wallride": self.wallride,
            "bridge": self.bridge,
            "logdrop": self.logdrop,
            "rockgardens": self.rockgardens,
        }
        with open(os.path.join(DATADIR, "track.json"), "w") as f:
            json.dump(meta, f, indent=2)
        print("TRACK", self.total, "m", n, "samples ->", path)


def increase_smooth(t):
    return t * t * (3 - 2 * t)


def write_obstacles(obstacles, path=None):
    path = path or os.path.join(DATADIR, "obstacles.bin")
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"OBS1", len(obstacles), 0))
        for o in obstacles:
            x, y, z, r, typ = o
            f.write(struct.pack("<ffffI", x, y, z, r, typ))
    print("OBSTACLES", len(obstacles), "->", path)


if __name__ == "__main__":
    t = Track()
    t.write_bin()
    print("length", t.total)
    print("finish", t.finishS)
    for j in t.jumps:
        print("jump", j)
