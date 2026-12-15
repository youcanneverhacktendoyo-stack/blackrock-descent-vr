"""Build the Blackrock Descent world in Blender and export world.glb."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import math
import random
import bpy
import bmesh
import numpy as np
from mathutils import Vector, Matrix, Euler

from common import (ASSETS, MODELDIR, TEXDIR, get_collection, mesh_object, make_material,
                    add_box, add_cylinder, add_cone, add_quad, export_glb, srgb_to_linear)
from trackgen import (Track, write_obstacles, F_START, F_FINISH, F_CP, F_JUMP, F_LIP,
                      F_ROCK, F_WALL, F_BRIDGE, F_LOGDROP)

RNG = random.Random(20261214)

COL = None
MAT = {}


def part(verts, faces, mat, uvs=None, colors=None, smooth=True):
    return {
        "verts": [tuple(v) for v in verts],
        "faces": [tuple(f) for f in faces],
        "mat": mat,
        "uvs": uvs,
        "colors": colors,
        "smooth": smooth,
    }


def combine(name, parts, collection=None):
    verts, faces, uvs, colors, face_mats, face_smooth = [], [], [], [], [], []
    mats = []
    for p in parts:
        if p["mat"] not in mats:
            mats.append(p["mat"])
        mi = mats.index(p["mat"])
        base = len(verts)
        verts.extend(p["verts"])
        for f in p["faces"]:
            faces.append(tuple(base + i for i in f))
            face_mats.append(mi)
            face_smooth.append(p["smooth"])
        pu = p["uvs"]
        if pu is None:
            pu = [(0, 0)] * sum(len(f) for f in p["faces"])
        uvs.extend(pu)
        pc = p["colors"]
        if pc is None:
            pc = [(1, 1, 1, 1)] * sum(len(f) for f in p["faces"])
        colors.extend(pc)
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.update()
    uvl = me.uv_layers.new(name="UVMap")
    for i, uv in enumerate(uvs):
        if i < len(uvl.data):
            uvl.data[i].uv = uv
    ca = me.color_attributes.new(name="Col", type="FLOAT_COLOR", domain="CORNER")
    for i, c in enumerate(colors):
        if i < len(ca.data):
            ca.data[i].color = (c[0], c[1], c[2], c[3] if len(c) > 3 else 1.0)
    for m in mats:
        me.materials.append(m)
    for i, poly in enumerate(me.polygons):
        poly.material_index = face_mats[i]
        poly.use_smooth = face_smooth[i]
    obj = bpy.data.objects.new(name, me)
    (collection or COL).objects.link(obj)
    return obj


def cylinder_part(center, r_bottom, r_top, height, mat, segments=10, uv_scale=1.0,
                  color=None, cap_bottom=True, cap_top=True):
    cx, cy, cz = center
    verts, faces, uvs, colors = [], [], [], []
    for i in range(segments):
        a = 2 * math.pi * i / segments
        verts.append((cx + math.cos(a) * r_bottom, cy + math.sin(a) * r_bottom, cz))
    for i in range(segments):
        a = 2 * math.pi * i / segments
        verts.append((cx + math.cos(a) * r_top, cy + math.sin(a) * r_top, cz + height))
    for i in range(segments):
        j = (i + 1) % segments
        faces.append((i, j, segments + j, segments + i))
        for k in (i, j, segments + j, segments + i):
            uvs.append((k % segments / segments, 0 if k < segments else 1))
            colors.append(color or (1, 1, 1, 1))
    if cap_bottom:
        idx = len(verts)
        verts.append((cx, cy, cz))
        for i in range(segments):
            j = (i + 1) % segments
            faces.append((idx, j, i))
            uvs.extend([(0.5, 0.5), (0, 0), (1, 0)])
            colors.extend([color or (1, 1, 1, 1)] * 3)
    if cap_top:
        idx = len(verts)
        verts.append((cx, cy, cz + height))
        for i in range(segments):
            j = (i + 1) % segments
            faces.append((idx, segments + i, segments + j))
            uvs.extend([(0.5, 0.5), (0, 1), (1, 1)])
            colors.extend([color or (1, 1, 1, 1)] * 3)
    return part(verts, faces, mat, uvs, colors, smooth=True)


def box_part(center, size, mat, color=None, uv_scale=1.0):
    cx, cy, cz = center
    sx, sy, sz = size
    verts = [
        (cx - sx / 2, cy - sy / 2, cz - sz / 2), (cx + sx / 2, cy - sy / 2, cz - sz / 2),
        (cx + sx / 2, cy + sy / 2, cz - sz / 2), (cx - sx / 2, cy + sy / 2, cz - sz / 2),
        (cx - sx / 2, cy - sy / 2, cz + sz / 2), (cx + sx / 2, cy - sy / 2, cz + sz / 2),
        (cx + sx / 2, cy + sy / 2, cz + sz / 2), (cx - sx / 2, cy + sy / 2, cz + sz / 2),
    ]
    faces = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    uvs = []
    for f in faces:
        for vi in f:
            v = verts[vi]
            uvs.append((v[0] * uv_scale + v[2] * uv_scale, v[1] * uv_scale))
    return part(verts, faces, mat, uvs, [color or (1, 1, 1, 1)] * sum(len(f) for f in faces),
                smooth=False)


def quad_part(p0, p1, p2, p3, mat, uv=(0, 0, 1, 1), color=None, smooth=False):
    u0, v0, u1, v1 = uv
    return part([p0, p1, p2, p3], [(0, 1, 2, 3)], mat,
                [(u0, v0), (u1, v0), (u1, v1), (u0, v1)],
                [color or (1, 1, 1, 1)] * 4, smooth=smooth)


def make_materials():
    global MAT
    MAT["terrain"] = make_material("Terrain", tex="terrain_dirt", normal_tex="terrain_dirt_n",
                                   roughness=0.97)
    MAT["trail"] = make_material("Trail", tex="trail", normal_tex="trail_n", roughness=0.94)
    MAT["bark"] = make_material("Bark", tex="bark", normal_tex="bark_n", roughness=0.95)
    MAT["birch"] = make_material("BirchBark", tex="birch", roughness=0.9)
    MAT["needles"] = make_material("Needles", tex="needles", alpha_clip=True, roughness=0.88, double_sided=True)
    MAT["leaves"] = make_material("Leaves", tex="foliage_leaves", alpha_clip=True,
                                  double_sided=True, roughness=0.85)
    MAT["rock"] = make_material("Rock", tex="rock", normal_tex="rock_n", roughness=0.92,
                                double_sided=False)
    MAT["grass"] = make_material("FoliageGrass", tex="foliage_grass", alpha_clip=True,
                                 double_sided=True, roughness=0.9)
    MAT["fern"] = make_material("FoliageFern", tex="foliage_fern", alpha_clip=True,
                                double_sided=True, roughness=0.9)
    MAT["bush"] = make_material("FoliageBush", tex="foliage_bush", alpha_clip=True,
                                double_sided=True, roughness=0.9)
    MAT["wood"] = make_material("Wood", tex="wood", normal_tex="wood_n", roughness=0.88, double_sided=True)
    MAT["metal"] = make_material("Metal", tex="metal", roughness=0.42, metallic=0.75)
    MAT["white"] = make_material("White", base=(0.8, 0.8, 0.8, 1), roughness=0.8)
    MAT["tape"] = make_material("CourseTape", base=(0.9, 0.9, 0.9, 1), roughness=0.55,
                                double_sided=True)
    MAT["post"] = make_material("TapePost", base=(0.48, 0.35, 0.22, 1), roughness=0.82)
    MAT["dark"] = make_material("Dark", base=(0.035, 0.045, 0.045, 1), roughness=0.9)
    MAT["orange"] = make_material("Orange", base=(0.8, 0.22, 0.025, 1), roughness=0.65)
    MAT["banner"] = make_material("BannerFabric", base=(0.025, 0.075, 0.06, 1), roughness=0.92,
                                  double_sided=True)
    MAT["checker"] = make_material("Checker", base=(0.9, 0.9, 0.9, 1), roughness=0.8,
                                  double_sided=True)
    MAT["skin"] = make_material("Skin", base=(0.45, 0.30, 0.22, 1), roughness=0.8)
    MAT["pants"] = make_material("Pants", base=(0.04, 0.045, 0.05, 1), roughness=0.95)
    MAT["jacket1"] = make_material("Jacket1", base=(0.55, 0.09, 0.03, 1), roughness=0.85)
    MAT["jacket2"] = make_material("Jacket2", base=(0.05, 0.18, 0.28, 1), roughness=0.85)
    MAT["jacket3"] = make_material("Jacket3", base=(0.5, 0.4, 0.05, 1), roughness=0.85)
    MAT["emissive_red"] = make_material("StartLight", base=(0.4, 0.02, 0.01, 1),
                                        emissive=(0.9, 0.03, 0.01), emissive_strength=4.0,
                                        roughness=0.4)
    for name in ["banner_start", "banner_finish", "banner_cp1", "banner_cp2", "banner_cp3",
                 "banner_cp4", "sign_jump", "sign_rocks", "sign_wall", "sign_drop",
                 "sign_start"]:
        MAT["tex_" + name] = make_material("Text_" + name, tex=name, alpha_clip=True,
                                           double_sided=True, roughness=0.9,
                                           emissive=(0.6, 0.35, 0.15), emissive_strength=0.35)


def noise2(a, b):
    return (math.sin(a * 0.071 + b * 0.113) * 0.5 +
            math.sin(a * 0.173 - b * 0.137) * 0.3 +
            math.sin(a * 0.331 + b * 0.271) * 0.15 +
            math.sin(a * 0.719 - b * 0.613) * 0.05)


def terrain_h(track, s, lat):
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    base = smp["pos"][1] + lat * math.tan(smp["bank"]) + smp["ramp"]
    e = abs(lat) - hw
    if e <= 0.0:
        return base - 0.42
    n = noise2(s * 0.6, lat * 1.1)
    n2 = noise2(s * 2.1 + 13.0, lat * 3.3 - 7.0)
    if lat < 0:
        # uphill side climbs into the mountain
        h = base - 0.40 + e * 0.52 + e * 0.10 * n
        h += max(0.0, e - 24.0) * 0.35
    else:
        # exposed downhill side falls away, then rises to a far ridge
        h = base - 0.40 - e * 0.38 + e * 0.075 * n
        if e > 26.0:
            h += (e - 26.0) * 0.55
    h += 0.65 * n2 * min(1.0, e / 6.0)
    blend = min(1.0, e / 2.0)
    return (base - 0.42) * (1 - blend) + h * blend


def terrain_color(track, s, lat, h, slope):
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    e = abs(lat) - hw
    n = noise2(s * 0.9 + 4.0, lat * 1.7) * 0.5 + 0.5
    n2 = noise2(s * 3.7 - 9.0, lat * 5.1 + 2.0) * 0.5 + 0.5
    # Smooth 4-biome blend weights along track distance s (0..1894m)
    w_snow = clampf((460.0 - s) / 140.0, 0.0, 1.0)
    w_canyon = clampf((s - 960.0) / 100.0, 0.0, 1.0) * clampf((1520.0 - s) / 110.0, 0.0, 1.0)
    w_valley = clampf((s - 1460.0) / 110.0, 0.0, 1.0)
    w_forest = max(0.0, 1.0 - w_snow - w_canyon - w_valley)

    dirt = (np.array([0.94, 0.92, 0.90]) * w_snow +
            np.array([0.92, 0.86, 0.78]) * w_forest +
            np.array([1.05, 0.64, 0.44]) * w_canyon +
            np.array([0.78, 0.74, 0.66]) * w_valley)
    grass = (np.array([0.76, 0.82, 0.78]) * w_snow +
             np.array([0.52, 0.68, 0.34]) * w_forest +
             np.array([0.86, 0.52, 0.32]) * w_canyon +
             np.array([0.42, 0.72, 0.36]) * w_valley)
    forest = (np.array([0.48, 0.54, 0.48]) * w_snow +
              np.array([0.34, 0.46, 0.22]) * w_forest +
              np.array([0.66, 0.34, 0.20]) * w_canyon +
              np.array([0.28, 0.52, 0.26]) * w_valley)
    rock = (np.array([0.92, 0.94, 0.96]) * w_snow +
            np.array([0.76, 0.76, 0.73]) * w_forest +
            np.array([0.94, 0.46, 0.28]) * w_canyon +
            np.array([0.68, 0.72, 0.70]) * w_valley)

    if e < 1.8:
        c = dirt
    else:
        c = grass * (0.65 + 0.55 * n) + forest * (0.35 - 0.25 * n)
        # Snow patches on alpine summit slopes (Zone 1)
        if w_snow > 0.05:
            snow_patch = clampf((n * 0.8 + n2 * 0.5 - 0.45) * 2.2, 0.0, 1.0) * w_snow
            c = c * (1.0 - snow_patch * 0.75) + np.array([0.96, 0.98, 1.0]) * (snow_patch * 0.75)
        rock_mix = clampf((slope - 0.42) * 1.9 + (n2 - 0.60) * 1.4, 0, 1)
        c = c * (1 - rock_mix) + rock * rock_mix
        if e < 4.0:
            c = c * 0.8 + dirt * 0.2
    ao = 0.72 + 0.28 * n2
    c = c * ao
    lin = srgb_to_linear(np.clip(c, 0.01, 1.0))
    return (float(lin[0]), float(lin[1]), float(lin[2]), 1.0)


def clampf(v, a, b):
    return max(a, min(b, v))


def build_terrain(track):
    chunk_len = 100.0
    nchunks = int(math.ceil(track.total / chunk_len))
    lat_samples = np.linspace(-46, 46, 38)
    for ci in range(nchunks):
        s0 = ci * chunk_len
        s1 = min(track.total, (ci + 1) * chunk_len)
        ss = np.arange(s0, s1 + 0.01, 2.5)
        if len(ss) < 2:
            continue
        verts, faces, uvs, colors = [], [], [], []
        for si, s in enumerate(ss):
            for li, lat in enumerate(lat_samples):
                h = terrain_h(track, float(s), float(lat))
                smp = track.sample(float(s))
                p = smp["pos"] + smp["right"] * float(lat)
                verts.append((float(p[0]), float(-p[2]), float(h)))
                uvs.append((float(lat) / 3.2, float(s) / 3.2))
                slope = abs(terrain_h(track, float(s), float(lat) + 1.5) -
                            terrain_h(track, float(s), float(lat) - 1.5)) / 3.0
                colors.append(terrain_color(track, float(s), float(lat), h, slope))
        nlat = len(lat_samples)
        for si in range(len(ss) - 1):
            for li in range(nlat - 1):
                a = si * nlat + li
                b = a + 1
                c = a + nlat + 1
                d = a + nlat
                faces.append((a, b, c, d))
        obj = mesh_object("terrain_%02d" % ci, verts, faces, uvs, colors, MAT["terrain"],
                          smooth=True, collection=COL)
        obj["mtb_chunk"] = ci
    print("TERRAIN chunks", nchunks)


def trail_lat_samples(width):
    hw = width * 0.5
    inner = [(-hw + 2 * hw * i / 8.0) for i in range(9)]
    lats = [-hw - 1.8, -hw - 1.0, -hw - 0.35] + inner + [hw + 0.35, hw + 1.0, hw + 1.8]
    return lats


def trail_height(track, s, lat, hw):
    smp = track.sample(s)
    base = smp["pos"][1] + lat * math.tan(smp["bank"]) + smp["ramp"]
    if abs(lat) <= hw:
        rut = 0.022 * math.sin(s * 2.2 + lat * 5.0) + 0.014 * math.sin(s * 6.1 - lat * 3.2)
        edge = max(0.0, abs(lat) / max(hw, 0.1) - 0.72)
        return base + rut + edge * 0.16 * abs(math.tan(smp["bank"])) * 2.0
    e = abs(lat) - hw
    edge_h = base
    th = terrain_h(track, s, lat)
    t = min(1.0, e / 1.8)
    return edge_h * (1 - t) + th * t


def build_trail(track):
    chunk_len = 100.0
    nchunks = int(math.ceil(track.total / chunk_len))
    for ci in range(nchunks):
        s0 = ci * chunk_len
        s1 = min(track.total, (ci + 1) * chunk_len)
        ss = np.arange(s0, s1 + 0.01, 2.0)
        if len(ss) < 2:
            continue
        verts, faces, uvs, colors = [], [], [], []
        nlat = None
        for s in ss:
            smp = track.sample(float(s))
            hw = smp["width"] * 0.5
            lats = trail_lat_samples(smp["width"])
            nlat = len(lats)
            for lat in lats:
                h = trail_height(track, float(s), float(lat), hw)
                p = smp["pos"] + smp["right"] * float(lat)
                verts.append((float(p[0]), float(-p[2]), float(h)))
                uvs.append((float(lat) / 3.2, float(s) / 3.2))
                center = 1.0 - min(1.0, abs(lat) / max(hw, 0.1))
                c = np.array([0.92, 0.88, 0.82]) * (0.86 + 0.12 * center)
                rut = math.exp(-((abs(lat) - 0.38) / 0.22) ** 2)
                c *= (1.0 - 0.28 * rut)
                c *= (0.92 + 0.08 * math.sin(s * 1.7 + lat * 3.1))
                lin = srgb_to_linear(np.clip(c, 0.01, 1.0))
                colors.append((float(lin[0]), float(lin[1]), float(lin[2]), 1.0))
        for si in range(len(ss) - 1):
            for li in range(nlat - 1):
                a = si * nlat + li
                b = a + 1
                c = a + nlat + 1
                d = a + nlat
                faces.append((a, b, c, d))
        obj = mesh_object("trail_%02d" % ci, verts, faces, uvs, colors, MAT["trail"],
                          smooth=True, collection=COL)
        obj["mtb_chunk"] = ci
    print("TRAIL chunks", nchunks)


def icosphere_part(center, scale, mat, subdivisions=1, color=None, deform=0.0, seed=0):
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=subdivisions, radius=1.0)
    verts = []
    rng = random.Random(seed)
    for v in bm.verts:
        co = v.co.copy()
        if deform:
            co *= (1.0 + rng.uniform(-deform, deform))
        co = Vector((co.x * scale[0], co.y * scale[1], co.z * scale[2])) + Vector(center)
        verts.append(tuple(co))
    faces = [tuple(v.index for v in f.verts) for f in bm.faces]
    bm.free()
    uvs = []
    for f in faces:
        for vi in f:
            v = verts[vi]
            uvs.append((v[0] * 0.3, v[2] * 0.3))
    colors = [color or (1, 1, 1, 1)] * sum(len(f) for f in faces)
    return part(verts, faces, mat, uvs, colors, smooth=True)



def tube_part(a, b, r0, r1, mat, segments=10, color=None):
    va = Vector(a)
    vb = Vector(b)
    d = vb - va
    L = d.length
    if L < 1e-5:
        return None
    z = d.normalized()
    up = Vector((0, 0, 1)) if abs(z.z) < 0.92 else Vector((1, 0, 0))
    x = z.cross(up).normalized()
    y = z.cross(x).normalized()
    verts, faces, uvs, colors = [], [], [], []
    col = color or (1, 1, 1, 1)
    for ring, (p, r, v_uv) in enumerate([(va, r0, 0.0), (vb, r1, L)]):
        for i in range(segments):
            ang = 2.0 * math.pi * i / segments
            pt = p + (x * math.cos(ang) + y * math.sin(ang)) * r
            verts.append((pt.x, pt.y, pt.z))
            uvs.append((i / float(segments), v_uv))
            colors.append(col)
    for i in range(segments):
        ni = (i + 1) % segments
        faces.append((i, ni, segments + ni, segments + i))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def sculpted_rock_part(center, scale, mat, subdivisions=3, seed=0, color=(0.76, 0.74, 0.70, 1.0), strata=0.14):
    """Sculpted smooth-shaded stratified boulder/cliff using Blender bmesh."""
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=subdivisions, radius=1.0)
    cx, cy, cz = center
    sx, sy, sz = scale
    verts, uvs, colors = [], [], []
    for v in bm.verts:
        p = v.co
        n1 = noise2(p.x * 2.1 + seed * 3.1, p.y * 2.1 - p.z * 1.7 + seed * 1.9)
        n2 = noise2(p.z * 4.3 + seed * 5.7, p.x * 3.9 + p.y * 4.1)
        # Natural horizontal rock strata shelves + organic rounded faces
        shelf = math.sin(p.z * 5.2 + n1 * 1.4 + seed) * strata
        disp = 1.0 + 0.22 * n1 + 0.09 * n2 + shelf
        # Slightly flatten underside so rocks sit naturally in soil
        z_flat = p.z * (0.62 if p.z < 0 else 1.0)
        vx = cx + p.x * sx * disp
        vy = cy + p.y * sy * disp
        vz = cz + z_flat * sz * disp
        verts.append((vx, vy, vz))
        uvs.append((p.x * 0.5 + 0.5, p.z * 0.5 + 0.5))
        # Natural ground-contact ambient occlusion at bottom, sunlit crest at top
        ao = clampf(0.48 + 0.54 * (p.z * 0.5 + 0.5) + 0.10 * n2, 0.32, 1.08)
        colors.append((color[0] * ao, color[1] * ao, color[2] * ao, 1.0))
    faces = [tuple(v.index for v in f.verts) for f in bm.faces]
    bm.free()
    return part(verts, faces, mat, uvs, colors, smooth=True)

def bough_frond(origin, direction, length, width, droop, roll_rad, mat, shade=1.0, needle_color=(1, 1, 1, 1)):
    """Curved 3x2 3D pine-bough frond mapped to our 3D Cycles alpha-cutout needles.png sprite."""
    o = Vector(origin)
    d = Vector(direction)
    d_xy = Vector((d.x, d.y, 0.0))
    if d_xy.length < 1e-5:
        d_xy = Vector((1.0, 0.0, 0.0))
    else:
        d_xy.normalize()
    side = Vector((-d_xy.y, d_xy.x, 0.0))
    up = Vector((0.0, 0.0, 1.0))
    # Apply natural branch roll around branch axis
    cr, sr = math.cos(roll_rad), math.sin(roll_rad)
    side_r = side * cr + up * sr
    up_r = -side * sr + up * cr

    verts, faces, uvs, colors = [], [], [], []
    # 3 rows along bough (v=0 base -> v=1 tip) x 3 cols across width (u=0..1) for natural V-cup + droop
    us = [0.0, 0.5, 1.0]
    vs = [0.0, 0.45, 1.0]
    for iv, v in enumerate(vs):
        # Parabolic gravity droop + slight upturn at sunlit tip
        z_curve = d.z * length * v - droop * (v * v) + droop * 0.14 * (v * v * v)
        center = o + d_xy * (length * v) + Vector((0, 0, z_curve))
        s_row = shade * (0.72 + 0.34 * v)
        for iu, u in enumerate(us):
            off_w = (u - 0.5) * width
            # Subtle V-cup arch across the bough width so it never looks like a flat paper card
            cup = -abs(u - 0.5) * width * 0.16
            pt = center + side_r * off_w + up_r * cup
            verts.append((pt.x, pt.y, pt.z))
            uvs.append((u, v))
            colors.append((needle_color[0] * s_row,
                           needle_color[1] * s_row,
                           needle_color[2] * s_row, 1.0))
    for iv in range(2):
        for iu in range(2):
            a0 = iv * 3 + iu
            a1 = a0 + 1
            b0 = (iv + 1) * 3 + iu
            b1 = b0 + 1
            faces.append((a0, b0, b1, a1))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def make_conifer(name, height, base_radius, tiers, seed, needle_color=(1, 1, 1, 1)):
    """Realistic 3D branching Douglas-fir / Alpine Spruce with flared roots, woody limbs & feathered needle boughs."""
    rng = random.Random(seed)
    parts = []
    lean_x = rng.uniform(-0.22, 0.22)
    lean_y = rng.uniform(-0.22, 0.22)
    trunk_h = height * 0.90
    r_base = base_radius * 0.16

    # Multi-segment organically curved bark trunk
    t_pts = [
        (0.0, 0.0, -0.35),
        (lean_x * 0.25, lean_y * 0.25, trunk_h * 0.30),
        (lean_x * 0.65, lean_y * 0.65, trunk_h * 0.65),
        (lean_x, lean_y, trunk_h),
    ]
    t_rads = [r_base * 1.45, r_base * 0.92, r_base * 0.52, r_base * 0.16]
    for k in range(3):
        tp = tube_part(t_pts[k], t_pts[k + 1], t_rads[k], t_rads[k + 1], MAT["bark"],
                       segments=8, color=(0.74, 0.68, 0.62, 1))
        if tp:
            parts.append(tp)

    # 4 sculpted buttress root flares anchoring the trunk into the mountain soil
    for k in range(4):
        ra = k * (math.pi * 0.5) + rng.uniform(-0.35, 0.35)
        rp = tube_part((math.cos(ra) * r_base * 0.5, math.sin(ra) * r_base * 0.5, 0.65),
                       (math.cos(ra) * r_base * 2.4, math.sin(ra) * r_base * 2.4, -0.30),
                       r_base * 0.48, r_base * 0.18, MAT["bark"], segments=6,
                       color=(0.56, 0.50, 0.44, 1))
        if rp:
            parts.append(rp)

    # 8 natural branch whorls with real 3D wooden bough limbs + layered curved alpha-cutout pine boughs!
    whorls = max(tiers + 2, 8)
    z0 = height * 0.16
    for w in range(whorls):
        f = w / max(1, whorls - 1)
        z = z0 + (height * 0.78) * f
        cx = lean_x * f
        cy = lean_y * f
        profile = math.pow(1.0 - f * 0.86, 0.82)
        b_len = base_radius * profile * rng.uniform(0.92, 1.15)
        n_boughs = 6 if f < 0.35 else (5 if f < 0.72 else 4)
        twist = w * 1.17 + rng.uniform(-0.25, 0.25)
        ao_tier = 0.62 + 0.42 * f

        for bi in range(n_boughs):
            a = twist + 2.0 * math.pi * bi / n_boughs + rng.uniform(-0.18, 0.18)
            ca, sa = math.cos(a), math.sin(a)
            # Lower branches droop heavier; upper branches sweep upward
            pitch_z = -0.14 * (1.0 - f) + 0.32 * f + rng.uniform(-0.06, 0.06)
            bl = b_len * rng.uniform(0.86, 1.14)
            droop = bl * (0.28 * (1.0 - f) + 0.06)

            # Real 3D woody branch limb inside the foliage
            if bl > 0.55:
                lim = tube_part((cx, cy, z),
                                (cx + ca * bl * 0.68, cy + sa * bl * 0.68, z + pitch_z * bl * 0.68 - droop * 0.45),
                                r_base * (0.30 - 0.16 * f), r_base * 0.08, MAT["bark"],
                                segments=5, color=(0.65, 0.58, 0.50, 1))
                if lim:
                    parts.append(lim)

            # Primary horizontal-draped curved pine frond
            origin = (cx + ca * r_base * 0.35, cy + sa * r_base * 0.35, z + rng.uniform(-0.12, 0.12))
            fw = bl * rng.uniform(0.82, 1.05)
            shade = ao_tier * rng.uniform(0.88, 1.12)
            parts.append(bough_frond(origin, (ca, sa, pitch_z), bl * 1.12, fw, droop,
                                     rng.uniform(-0.22, 0.22), MAT["needles"], shade, needle_color))
            # Secondary angled cross-frond on lower/mid boughs for rich 3D volume from every VR angle!
            if f < 0.75:
                parts.append(bough_frond(origin, (ca, sa, pitch_z + 0.10), bl * 0.96, fw * 0.78, droop * 0.8,
                                         0.62 if (bi % 2 == 0) else -0.62, MAT["needles"], shade * 0.92, needle_color))

    # Slender natural spire leader crown (3 crossed vertical pine shoots at the top)
    top_z = z0 + height * 0.74
    top_h = height * 0.24
    for k in range(3):
        a = k * (math.pi / 3.0) + rng.uniform(-0.15, 0.15)
        ca, sa = math.cos(a), math.sin(a)
        w = base_radius * 0.32
        v0 = (lean_x - ca * w, lean_y - sa * w, top_z)
        v1 = (lean_x + ca * w, lean_y + sa * w, top_z)
        v2 = (lean_x + ca * w * 0.75, lean_y + sa * w * 0.75, top_z + top_h)
        v3 = (lean_x - ca * w * 0.75, lean_y - sa * w * 0.75, top_z + top_h)
        c = (needle_color[0] * 1.02, needle_color[1] * 1.04, needle_color[2] * 0.98, 1.0)
        parts.append(part([v0, v1, v2, v3], [(0, 1, 2, 3)], MAT["needles"],
                          [(0, 0), (1, 0), (1, 1), (0, 1)], [c, c, c, c], smooth=True))

    obj = combine(name, parts)
    return obj

def make_birch(name, height, seed):
    rng = random.Random(seed)
    parts = []
    parts.append(cylinder_part((0, 0, -0.2), 0.16, 0.07, height * 0.9 + 0.2, MAT["birch"],
                               segments=7, color=(1, 1, 1, 1)))
    # a few branches
    for i in range(4):
        z = height * rng.uniform(0.45, 0.8)
        a = rng.uniform(0, math.pi * 2)
        r = rng.uniform(1.2, 2.4)
        # thin angled branch as a box
        bx = box_part((math.cos(a) * r * 0.45, math.sin(a) * r * 0.45, z),
                      (r, 0.09, 0.09), MAT["birch"], color=(0.9, 0.9, 0.85, 1))
        parts.append(bx)
    # leaf blobs
    for i in range(5):
        z = height * rng.uniform(0.58, 0.98)
        a = rng.uniform(0, math.pi * 2)
        r = rng.uniform(1.2, 2.6)
        parts.append(icosphere_part((math.cos(a) * r, math.sin(a) * r, z),
                                    (rng.uniform(1.1, 2.0), rng.uniform(1.1, 2.0),
                                     rng.uniform(0.8, 1.4)),
                                    MAT["leaves"], subdivisions=1,
                                    deform=0.15, seed=seed * 31 + i,
                                    color=(rng.uniform(0.75, 1.0), rng.uniform(0.8, 1.05),
                                           rng.uniform(0.6, 0.85), 1)))
    return combine(name, parts)


def make_rock_mesh(name, radius, seed):
    sub = 3 if radius >= 0.7 else 2
    parts = [sculpted_rock_part((0, 0, -radius * 0.08), (radius * 1.28, radius * 1.08, radius * 0.76),
                                MAT["rock"], subdivisions=sub, seed=seed,
                                color=(0.76, 0.74, 0.70, 1.0), strata=0.11)]
    for i in range(2):
        a = seed * 1.7 + i * 2.3
        parts.append(sculpted_rock_part((math.cos(a) * radius * 0.72, math.sin(a) * radius * 0.60,
                                         -radius * 0.20),
                                        (radius * 0.58, radius * 0.48, radius * 0.38),
                                        MAT["rock"], subdivisions=2, seed=seed * 7 + i,
                                        color=(0.60, 0.58, 0.54, 1.0), strata=0.08))
    return combine(name, parts)


def cross_plane_mesh(name, width, height, mat, seed, color=(1, 1, 1, 1)):
    rng = random.Random(seed)
    parts = []
    for k in range(3):
        ang = k * math.pi / 3 + rng.uniform(-0.22, 0.22)
        dx = math.cos(ang) * width * 0.52
        dy = math.sin(ang) * width * 0.52
        nx = -math.sin(ang) * width * 0.14 * (1 if k % 2 == 0 else -1)
        ny = math.cos(ang) * width * 0.14 * (1 if k % 2 == 0 else -1)
        p0 = (-dx, -dy, -0.04)
        p1 = (dx, dy, -0.04)
        p2 = (dx * 1.15 + nx, dy * 1.15 + ny, height * rng.uniform(0.88, 1.08))
        p3 = (-dx * 1.15 + nx, -dy * 1.15 + ny, height * rng.uniform(0.88, 1.08))
        parts.append(quad_part(p0, p1, p2, p3, mat, uv=(0, 0, 1, 1), color=color))
    return combine(name, parts)


def place_instance(obj, s, lat, lift, track, scale=1.0, yaw=None, color=None):
    smp = track.sample(s)
    p = smp["pos"] + smp["right"] * lat
    h = terrain_h(track, s, lat) + lift
    obj.location = (float(p[0]), float(-p[2]), float(h))
    obj.rotation_euler = (0, 0, (yaw if yaw is not None else RNG.uniform(0, math.pi * 2)))
    obj.scale = (scale, scale, scale)
    return obj


def build_trees(track):
    base_meshes = [
        make_conifer("ConiferA", 19.0, 2.6, 8, 11, (0.80, 0.95, 0.72, 1)),
        make_conifer("ConiferB", 13.0, 2.2, 7, 22, (0.90, 1.05, 0.78, 1)),
        make_conifer("ConiferC", 25.0, 2.0, 9, 33, (0.68, 0.82, 0.62, 1)),
        make_conifer("ConiferD", 16.0, 2.8, 10, 55, (0.78, 0.98, 0.66, 1)),
        make_conifer("ConiferE", 22.0, 1.9, 10, 66, (0.62, 0.74, 0.55, 1)),
        make_birch("BirchA", 11.0, 44),
    ]
    base_meshes[0].hide_render = True
    for m in base_meshes:
        m.hide_viewport = True
        m.hide_render = True
    obstacles = []
    count = 0
    s = 12.0
    while s < track.total - 10:
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        if 0 < s - track.startS < 16 or track.finishS - 20 < s < track.finishS + 12:
            s += RNG.uniform(4, 8)
            continue
        for side in (-1, 1):
            n = 1 if RNG.random() < 0.65 else 2
            for k in range(n):
                if side < 0:
                    lat = -(hw + RNG.uniform(2.2, 34.0))
                else:
                    lat = hw + RNG.uniform(2.5, 28.0)
                if abs(lat) > 44:
                    continue
                # keep gates and wallride clear
                if any(abs(s - c) < 6 for c in track.checkpoints):
                    continue
                if track.wallride[0] - 2 < s < track.wallride[1] + 2 and side > 0:
                    continue
                kind = RNG.choices([0, 1, 2, 3, 4, 5], weights=[32, 24, 18, 12, 9, 5])[0]
                mesh = base_meshes[kind]
                if kind == 5:
                    lat *= 0.85
                    if abs(lat) < hw + 3.5:
                        continue
                obj = bpy.data.objects.new("Tree_%04d" % count, mesh.data)
                COL.objects.link(obj)
                sc = RNG.uniform(0.78, 1.35)
                place_instance(obj, s, lat, -0.25, track, sc)
                if abs(lat) < hw + 9.0 and kind != 3:
                    obstacles.append((float(obj.location.x), float(obj.location.y + 0.5),
                                      float(obj.location.z), 0.42 * sc, 1))
                count += 1
        s += RNG.uniform(3.2, 6.5)
    # background ridge trees
    for i in range(420):
        s = RNG.uniform(10, track.total - 10)
        side = -1 if RNG.random() < 0.6 else 1
        lat = side * RNG.uniform(32, 45)
        kind = RNG.choices([0, 1, 2, 3, 4], weights=[30, 24, 20, 14, 12])[0]
        mesh = base_meshes[kind]
        obj = bpy.data.objects.new("BgTree_%04d" % i, mesh.data)
        COL.objects.link(obj)
        place_instance(obj, s, lat, -0.2, track, RNG.uniform(0.9, 1.6))
        count += 1
    print("TREES", count)
    return obstacles


def build_rocks(track):
    meshes = [make_rock_mesh("RockA", 0.8, 3), make_rock_mesh("RockB", 0.5, 7),
              make_rock_mesh("RockC", 1.3, 11), make_rock_mesh("Pebble", 0.22, 19)]
    for m in meshes:
        m.hide_viewport = True
        m.hide_render = True
    obstacles = []
    count = 0
    for a, b in track.rockgardens:
        ss = np.arange(a, b, 2.4)
        for s in ss:
            smp = track.sample(float(s))
            hw = smp["width"] * 0.5
            for k in range(3):
                lat = RNG.uniform(-hw * 0.9, hw * 0.9)
                if abs(lat) < 0.7:
                    continue
                mesh = meshes[RNG.randrange(0, 3)]
                obj = bpy.data.objects.new("RockGarden_%04d" % count, mesh.data)
                COL.objects.link(obj)
                place_instance(obj, float(s), lat, -0.28, track, RNG.uniform(0.45, 1.0))
                if abs(lat) < hw + 1.0:
                    obstacles.append((float(obj.location.x), float(obj.location.y + 0.3),
                                      float(obj.location.z), 0.55, 2))
                count += 1
    for i in range(240):
        s = RNG.uniform(15, track.total - 15)
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        side = -1 if RNG.random() < 0.55 else 1
        lat = side * (hw + RNG.uniform(0.5, 18.0))
        mesh = meshes[RNG.randrange(0, 4)]
        obj = bpy.data.objects.new("Rock_%04d" % i, mesh.data)
        COL.objects.link(obj)
        place_instance(obj, s, lat, -0.2, track, RNG.uniform(0.4, 1.2))
        if abs(lat) < hw + 2.0 and mesh is not meshes[3]:
            obstacles.append((float(obj.location.x), float(obj.location.y + 0.25),
                              float(obj.location.z), 0.5, 2))
        count += 1
    # In-track split-line boulders (force active line choice on fast chutes)
    split_spots = [
        (85, -1.1), (145, 1.2), (245, -1.0), (410, 1.3), (530, -1.2),
        (640, 1.1), (745, -1.3), (880, 1.2), (1040, -1.1), (1180, 1.2),
        (1290, -1.2), (1430, 1.1), (1515, -1.1), (1665, 1.2),
    ]
    for si, (ss, slat) in enumerate(split_spots):
        mesh = meshes[si % 2]
        obj = bpy.data.objects.new("SplitBoulder_%02d" % si, mesh.data)
        COL.objects.link(obj)
        place_instance(obj, float(ss), float(slat), -0.18, track, 0.72)
        obstacles.append((float(obj.location.x), float(obj.location.y),
                          float(obj.location.z), 0.58, 2))
        count += 1
    # embedded pebbles and trail-side stones
    for i in range(900):
        s = RNG.uniform(8, track.total - 8)
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        lat = RNG.uniform(-hw * 0.9, hw * 0.9)
        mesh = meshes[3]
        obj = bpy.data.objects.new("Pebble_%04d" % i, mesh.data)
        COL.objects.link(obj)
        p = smp["pos"] + smp["right"] * lat
        h = track.surface_height(s, lat) + 0.015
        obj.location = (float(p[0]), float(-p[2]), float(h))
        obj.rotation_euler = (0, 0, RNG.uniform(0, math.pi * 2))
        sc = RNG.uniform(0.45, 1.25)
        obj.scale = (sc, sc, sc)
        count += 1
    print("ROCKS", count)
    return obstacles


def build_foliage(track):
    meshes = [
        cross_plane_mesh("GrassClump", 1.0, 0.65, MAT["grass"], 5, (0.9, 1.0, 0.8, 1)),
        cross_plane_mesh("FernClump", 1.5, 0.9, MAT["fern"], 6, (0.9, 1.0, 0.8, 1)),
        cross_plane_mesh("BushClump", 1.8, 1.4, MAT["bush"], 7, (0.9, 0.95, 0.8, 1)),
    ]
    for m in meshes:
        m.hide_viewport = True
        m.hide_render = True
    count = 0
    for i in range(6200):
        s = RNG.uniform(8, track.total - 8)
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        side = -1 if RNG.random() < 0.5 else 1
        if RNG.random() < 0.55:
            lat = side * (hw + RNG.uniform(0.15, 3.0))
        else:
            lat = side * (hw + RNG.uniform(3.0, 17.0))
        kind = RNG.choices([0, 1, 2], weights=[64, 24, 12])[0]
        mesh = meshes[kind]
        obj = bpy.data.objects.new("Foliage_%04d" % i, mesh.data)
        COL.objects.link(obj)
        place_instance(obj, s, lat, -0.05, track, RNG.uniform(0.8, 1.7))
        count += 1
    print("FOLIAGE", count)


def banner_quad(name, track, s, lat, bottom, width, height, tex_mat, fabric=True,
                fabric_color=None):
    smp = track.sample(s)
    p = smp["pos"] + smp["right"] * lat
    up = np.array([0.0, 1.0, 0.0])
    right = smp["right"]
    y0 = float(p[1]) + bottom
    y1 = y0 + height
    x0 = p - right * (width * 0.5)
    x1 = p + right * (width * 0.5)
    parts = []
    if fabric:
        parts.append(quad_part((x0[0], -x0[2], y0), (x1[0], -x1[2], y0),
                               (x1[0], -x1[2], y1), (x0[0], -x0[2], y1),
                               MAT["banner"], color=fabric_color or (1, 1, 1, 1)))
    off = -smp["tan"] * 0.012
    parts.append(quad_part((x0[0] + off[0], -(x0[2] + off[2]), y0 + 0.02),
                           (x1[0] + off[0], -(x1[2] + off[2]), y0 + 0.02),
                           (x1[0] + off[0], -(x1[2] + off[2]), y1 - 0.02),
                           (x0[0] + off[0], -(x0[2] + off[2]), y1 - 0.02),
                           tex_mat, uv=(0, 1, 1, 0)))
    combine(name, parts)



def build_course_tape(track):
    posts = []
    tape = []
    red = (0.72, 0.025, 0.012, 1)
    white = (0.92, 0.92, 0.86, 1)
    for side in (-1, 1):
        prev = None
        idx = 0
        for s in np.arange(2.0, min(track.total - 2, track.finishS + 16), 8.0):
            smp = track.sample(float(s))
            hw = smp["width"] * 0.5
            lat = side * (hw + 0.75)
            p = smp["pos"] + smp["right"] * lat
            base = terrain_h(track, float(s), float(lat))
            x = float(p[0])
            y = -float(p[2])
            z = float(base)
            posts.append(box_part((x, y, z + 0.48), (0.06, 0.06, 0.96), MAT["post"]))
            top = z + 0.78
            if prev is not None:
                px, py, pz = prev
                col = red if (idx % 2 == 0) else white
                tape.append(quad_part((px, py, pz + 0.55), (x, y, z + 0.55),
                                      (x, y, z + 0.72), (px, py, pz + 0.72),
                                      MAT["tape"], color=col))
            prev = (x, y, z)
            idx += 1
    combine("CoursePosts", posts)
    combine("CourseTape", tape)


def build_start_gate(track):
    s = 8.0
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    p = smp["pos"]
    right = smp["right"]
    fwd = smp["tan"]
    y = float(p[1]) + smp["ramp"]
    span_half = hw + 1.15
    x0 = p - right * span_half
    x1 = p + right * span_half
    parts = []
    post_h = 5.65
    # Peeled round timber A-frame towers with stone/steel plinths & diagonal steel struts
    for side, x in ((-1, x0), (1, x1)):
        bx, by = float(x[0]), -float(x[2])
        parts.append(cylinder_part((bx, by, y - 0.15), 0.42, 0.34, 0.55, MAT["metal"], segments=12))
        parts.append(cylinder_part((bx, by, y + 0.35), 0.24, 0.20, post_h - 0.35, MAT["wood"], segments=12))
        # Outer angled timber A-frame brace
        ox = p + right * (side * (span_half + 1.05))
        parts.append(tube_part((float(ox[0]), -float(ox[2]), y - 0.1), (bx, by, y + post_h - 0.65),
                               0.16, 0.13, MAT["wood"], segments=10))
        # Steel collar rings
        for zh in (1.5, 3.6, post_h - 0.55):
            parts.append(cylinder_part((bx, by, y + zh), 0.25, 0.25, 0.14, MAT["metal"], segments=12))
    # Dual overhead tubular steel truss chords + zig-zag diagonal cross-bracing
    pL_top = (float(x0[0]), -float(x0[2]), y + post_h)
    pR_top = (float(x1[0]), -float(x1[2]), y + post_h)
    pL_bot = (float(x0[0]), -float(x0[2]), y + post_h - 0.70)
    pR_bot = (float(x1[0]), -float(x1[2]), y + post_h - 0.70)
    parts.append(tube_part(pL_top, pR_top, 0.16, 0.16, MAT["wood"], segments=12))
    parts.append(tube_part(pL_bot, pR_bot, 0.09, 0.09, MAT["metal"], segments=10))
    n_truss = 10
    for k in range(n_truss):
        t0 = k / float(n_truss)
        t1 = (k + 1) / float(n_truss)
        a_top = tuple(pL_top[j] * (1 - t0) + pR_top[j] * t0 for j in range(3))
        b_top = tuple(pL_top[j] * (1 - t1) + pR_top[j] * t1 for j in range(3))
        a_bot = tuple(pL_bot[j] * (1 - t0) + pR_bot[j] * t0 for j in range(3))
        b_bot = tuple(pL_bot[j] * (1 - t1) + pR_bot[j] * t1 for j in range(3))
        parts.append(tube_part(a_bot, b_top, 0.045, 0.045, MAT["metal"], segments=6))
        parts.append(tube_part(a_top, b_bot, 0.045, 0.045, MAT["metal"], segments=6))
    # Cylindrical LED start-light housings mounted beneath lower truss chord
    for i in range(5):
        xx = (i - 2) * 0.85
        lx = float(p[0] + right[0] * xx)
        ly = -float(p[2] + right[2] * xx)
        lz = y + post_h - 0.92
        parts.append(tube_part((lx - float(fwd[0]) * 0.18, ly + float(fwd[2]) * 0.18, lz),
                               (lx + float(fwd[0]) * 0.10, ly - float(fwd[2]) * 0.10, lz),
                               0.16, 0.14, MAT["metal"], segments=12))
    combine("StartGate", [pt for pt in parts if pt is not None])
    banner_quad("StartBanner", track, s, 0, post_h - 2.65, 9.0, 1.85, MAT["tex_banner_start"])
    # Sculpted round glowing LED start lenses
    lights = []
    for i in range(5):
        xx = (i - 2) * 0.85
        lx = float(p[0] + right[0] * xx - fwd[0] * 0.16)
        ly = -float(p[2] + right[2] * xx - fwd[2] * 0.16)
        lights.append(icosphere_part((lx, ly, y + post_h - 0.92), (0.12, 0.10, 0.12),
                                     MAT["emissive_red"], subdivisions=2, color=(1, 1, 1, 1)))
    combine("StartLights", lights)


def build_checkpoint_gates(track):
    for i, cs in enumerate(track.checkpoints):
        smp = track.sample(cs)
        hw = smp["width"] * 0.5
        p = smp["pos"]
        right = smp["right"]
        y = float(p[1]) + smp["ramp"]
        parts = []
        cL = p - right * (hw + 0.85)
        cR = p + right * (hw + 0.85)
        for x in (cL, cR):
            parts.append(cylinder_part((float(x[0]), -float(x[2]), y - 0.1), 0.13, 0.10, 3.6,
                                       MAT["metal"], segments=10))
        parts.append(tube_part((float(cL[0]), -float(cL[2]), y + 3.45),
                               (float(cR[0]), -float(cR[2]), y + 3.45), 0.08, 0.08, MAT["metal"], segments=10))
        parts.append(tube_part((float(cL[0]), -float(cL[2]), y + 3.10),
                               (float(cR[0]), -float(cR[2]), y + 3.10), 0.055, 0.055, MAT["metal"], segments=8))
        combine("CPGate_%d" % (i + 1), [pt for pt in parts if pt is not None])
        banner_quad("CPBanner_%d" % (i + 1), track, cs, 0, 2.55, 4.0, 0.95,
                    MAT["tex_banner_cp%d" % (i + 1)])
        # gate flags
        for side in (-1, 1):
            build_flag(track, cs, side * (hw + 1.3), 3.8, "Flag_CP%d_%s" % (i + 1, side),
                       (0.85, 0.1, 0.02))


def build_finish(track):
    s = track.finishS - 4.0
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    p = smp["pos"]
    right = smp["right"]
    y = float(p[1]) + smp["ramp"]
    half = hw + 2.0
    parts = []
    for x in (p - right * half, p + right * half):
        parts.append(box_part((float(x[0]), -float(x[2]), y + 3.5), (0.55, 0.55, 7.0),
                              MAT["wood"]))
    span = float(np.linalg.norm((p + right * half) - (p - right * half))) + 0.8
    parts.append(box_part((float(p[0]), -float(p[2]), y + 6.8), (span, 0.6, 0.6), MAT["wood"]))
    parts.append(box_part((float(p[0]), -float(p[2]), y + 6.0), (span, 0.25, 0.25), MAT["metal"]))
    # diagonal truss bars
    for i in range(8):
        t = (i + 0.5) / 8
        xx = -half + 2 * half * t
        parts.append(box_part((float(p[0] + right[0] * xx), -float(p[2] + right[2] * xx),
                               y + 6.35), (0.12, 0.12, 0.9), MAT["metal"]))
    combine("FinishArch", parts)
    banner_quad("FinishBanner", track, s, 0, 4.2, 10.5, 2.3, MAT["tex_banner_finish"])
    # checkered panels flanking the finish
    for side in (-1, 1):
        parts = []
        for row in range(5):
            for col in range(7):
                colr = (0.9, 0.9, 0.9, 1) if (row + col) % 2 == 0 else (0.02, 0.02, 0.02, 1)
                x = p + right * (side * (half - 1.0)) + np.array([0, 0, 0])
                # panel on a small board beside the arch
                px = -3.3 + col * 0.46
                pz = y + 2.4 + row * 0.38
                base_x = float(p[0] + right[0] * (side * (half + 0.7)))
                base_z = -float(p[2] + right[2] * (side * (half + 0.7)))
                parts.append(box_part((base_x + 0.02 * side, base_z, pz),
                                      (0.05, 0.42, 0.36), MAT["checker"], color=colr))
        combine("FinishChecker_%s" % side, parts)
    # spectator barrier
    build_barrier(track, s - 2, 12, 6.0)


def build_flag(track, s, lat, pole_h, name, color):
    smp = track.sample(s)
    p = smp["pos"] + smp["right"] * lat
    y = float(p[1])
    parts = [cylinder_part((float(p[0]), -float(p[2]), y), 0.045, 0.035, pole_h,
                           MAT["metal"], segments=6)]
    base = 0.0
    # segmented cloth: 5 segments, parented left-to-right
    prev = None
    for i in range(5):
        seg_w = 0.46
        seg_h = 1.0 - i * 0.06
        vx = (i * seg_w, 0, 0)
        verts = [(0, 0, 0), (seg_w, 0, 0), (seg_w, 0, seg_h), (0, 0, seg_h)]
        faces = [(0, 1, 2, 3)]
        uvs = [(0, 0), (1, 0), (1, 1), (0, 1)]
        col = (color[0], color[1], color[2], 1) if i % 2 == 0 else (0.92, 0.92, 0.9, 1)
        parts_seg = part(verts, faces, MAT["banner"], uvs, [col] * 4)
        seg = combine(name + "_seg%d" % i, [parts_seg])
        if prev is None:
            seg.location = (float(p[0]), -float(p[2]), y + pole_h - 0.05)
        else:
            seg.parent = prev
            seg.location = (0.46, 0, 0)
        seg.rotation_euler = (0, 0, 0)
        prev = seg
    pole = combine(name + "_pole", parts)
    # animation action on segments
    for i in range(5):
        seg = bpy.data.objects.get(name + "_seg%d" % i)
        if not seg:
            continue
        seg.rotation_mode = "XYZ"
        for f, ang in [(1, 0.0), (24, 0.12), (48, -0.08), (72, 0.10), (96, 0.0)]:
            seg.rotation_euler[2] = ang + i * 0.04
            seg.keyframe_insert("rotation_euler", frame=f)
    return pole, prev


def build_barrier(track, s, length_before, length_after):
    # simple metal crowd barrier on both sides at finish
    for side in (-1, 1):
        parts = []
        step = 2.0
        for s2 in np.arange(s - length_before, s + length_after, step):
            smp = track.sample(float(s2))
            hw = smp["width"] * 0.5
            p = smp["pos"] + smp["right"] * (side * (hw + 2.2))
            y = float(p[1]) + smp["ramp"]
            parts.append(box_part((float(p[0]), -float(p[2]), y + 0.55),
                                  (0.08, 0.08, 1.1), MAT["metal"]))
            parts.append(box_part((float(p[0]), -float(p[2]), y + 1.0),
                                  (step, 0.05, 0.06), MAT["metal"]))
        combine("Barrier_%s" % side, parts)


def build_signs(track):
    def sign(s, lat, tex, name):
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        p = smp["pos"] + smp["right"] * (lat if lat is not None else hw + 1.6)
        y = float(p[1])
        bx, by = float(p[0]), -float(p[2])
        rvec = smp["right"]
        # Peeled round timber post + angled cedar roof cap + rounded twin crossbar brackets
        parts = [
            cylinder_part((bx, by, y - 0.1), 0.09, 0.075, 2.25, MAT["wood"], segments=10),
            cylinder_part((bx, by, y + 1.72), 0.10, 0.10, 0.10, MAT["metal"], segments=10),
            tube_part((bx - float(rvec[0]) * 0.66, by + float(rvec[2]) * 0.66, y + 2.08),
                      (bx + float(rvec[0]) * 0.66, by - float(rvec[2]) * 0.66, y + 2.08),
                      0.075, 0.075, MAT["wood"], segments=8),
            tube_part((bx - float(rvec[0]) * 0.62, by + float(rvec[2]) * 0.62, y + 1.44),
                      (bx + float(rvec[0]) * 0.62, by - float(rvec[2]) * 0.62, y + 1.44),
                      0.05, 0.05, MAT["wood"], segments=8),
            tube_part((bx - float(rvec[0]) * 0.60, by + float(rvec[2]) * 0.60, y + 1.76),
                      (bx + float(rvec[0]) * 0.60, by - float(rvec[2]) * 0.60, y + 1.76),
                      0.26, 0.26, MAT["orange"], segments=6),
        ]
        combine(name, [pt for pt in parts if pt is not None])
        # text overlay slightly toward track
        banner_quad(name + "_text", track, s, (lat if lat is not None else hw + 1.6),
                    1.45, 1.15, 0.5, MAT["tex_" + tex], fabric=False)

    for j in track.jumps:
        sign(j["sLip"] - 8, None, "sign_jump", "SignJump")
    for a, b in track.rockgardens:
        sign(a - 5, None, "sign_rocks", "SignRocks")
    sign(track.wallride[0] - 8, None, "sign_wall", "SignWall")
    sign(track.logdrop[0] - 8, None, "sign_drop", "SignDrop")
    sign(track.startS - 2, None, "sign_start", "SignStart")


def build_bridge(track):
    a, b = track.bridge
    parts_deck = []
    parts_rails = []
    lats = [-1.9, -1.2, -0.4, 0.4, 1.2, 1.9]
    ss = np.arange(a, b + 0.01, 2.0)
    for s in ss:
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        for lat in lats:
            p = smp["pos"] + smp["right"] * lat
            h = float(p[1]) + smp["ramp"] + 0.08
            # deck height
            pass
    # deck as quads
    verts, faces, uvs, colors = [], [], [], []
    for si, s in enumerate(ss):
        smp = track.sample(float(s))
        for lat in (-1.9, 1.9):
            p = smp["pos"] + smp["right"] * lat
            h = float(p[1]) + smp["ramp"] + 0.10
            verts.append((float(p[0]), float(-p[2]), float(h)))
            uvs.append((0 if lat < 0 else 1, si * 0.2))
            colors.append((1, 1, 1, 1))
    for si in range(len(ss) - 1):
        i = si * 2
        faces.append((i, i + 1, i + 3, i + 2))
    deck = mesh_object("BridgeDeck", verts, faces, uvs, colors, MAT["wood"], smooth=False,
                       collection=COL)
    # rails and posts
    for side in (-1, 1):
        for s in np.arange(a, b + 0.01, 3.0):
            smp = track.sample(float(s))
            p = smp["pos"] + smp["right"] * (side * 2.0)
            h = float(p[1]) + smp["ramp"] + 0.1
            parts_rails.append(box_part((float(p[0]), -float(p[2]), h + 0.55),
                                        (0.10, 0.10, 1.1), MAT["wood"]))
        # top rail strip
        for si in range(len(ss) - 1):
            smp0 = track.sample(float(ss[si]))
            smp1 = track.sample(float(ss[si + 1]))
            p0 = smp0["pos"] + smp0["right"] * (side * 2.0)
            p1 = smp1["pos"] + smp1["right"] * (side * 2.0)
            y0 = float(p0[1]) + smp0["ramp"] + 1.12
            y1 = float(p1[1]) + smp1["ramp"] + 1.12
            parts_rails.append(box_part((float((p0[0] + p1[0]) * 0.5),
                                         -float((p0[2] + p1[2]) * 0.5), (y0 + y1) * 0.5),
                                        (float(np.linalg.norm(p1 - p0)) + 0.1, 0.10, 0.10),
                                        MAT["wood"]))
    combine("BridgeRails", parts_rails)


def build_wallride(track):
    a, b = track.wallride
    smp_mid = track.sample((a + b) * 0.5)
    side = 1 if smp_mid["bank"] > 0 else -1
    verts, faces, uvs, colors = [], [], [], []
    ss = np.arange(a, b + 0.01, 2.0)
    for si, s in enumerate(ss):
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        lat_b = hw - 0.1
        lat_t = hw + 0.65
        p0 = smp["pos"] + smp["right"] * (side * lat_b)
        p1 = smp["pos"] + smp["right"] * (side * lat_t)
        y0 = float(p0[1]) + smp["ramp"]
        y1 = float(p1[1]) + smp["ramp"] + 2.35
        verts.append((float(p0[0]), -float(p0[2]), y0))
        verts.append((float(p1[0]), -float(p1[2]), y1))
        uvs.extend([(0, si * 0.2), (1, si * 0.2)])
        colors.extend([(0.85, 0.8, 0.7, 1), (0.95, 0.9, 0.8, 1)])
    for si in range(len(ss) - 1):
        i = si * 2
        faces.append((i, i + 2, i + 3, i + 1))
    mesh_object("Wallride", verts, faces, uvs, colors, MAT["wood"], smooth=False,
                collection=COL)
    # support posts
    parts = []
    for s in np.arange(a, b + 0.01, 4.0):
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        p = smp["pos"] + smp["right"] * (side * (hw + 0.8))
        y = float(p[1]) + smp["ramp"]
        parts.append(box_part((float(p[0]), -float(p[2]), y + 1.2), (0.2, 0.2, 2.4),
                              MAT["wood"]))
    combine("WallridePosts", parts)


def build_logdrop(track):
    a, b = track.logdrop
    s = a + 1.0
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    p = smp["pos"]
    y = float(p[1]) + smp["ramp"] + 0.28
    # horizontal log across the trail
    parts = []
    segs = 10
    r = 0.34
    length = hw * 2 - 0.4
    verts, faces, uvs, colors = [], [], [], []
    for i in range(segs + 1):
        t = i / segs
        x = -length * 0.5 + length * t
        for k in range(6):
            ang = 2 * math.pi * k / 6
            verts.append((float(p[0] + smp["right"][0] * x + math.cos(ang) * r),
                          -float(p[2] + smp["right"][2] * x),
                          float(y + math.sin(ang) * r)))
            uvs.append((t * 2, k / 6))
            colors.append((0.9, 0.85, 0.8, 1))
    for i in range(segs):
        for k in range(6):
            a0 = i * 6 + k
            a1 = i * 6 + (k + 1) % 6
            b0 = (i + 1) * 6 + k
            b1 = (i + 1) * 6 + (k + 1) % 6
            faces.append((a0, b0, b1, a1))
    mesh_object("LogDrop", verts, faces, uvs, colors, MAT["bark"], smooth=True,
                collection=COL)


def loft_profile(rings, mat, segments=14, color=None, cap_bottom=True, cap_top=True):
    """Smooth anatomical 3D loft through (center_xyz, rx, ry) elliptical cross-section rings."""
    verts, faces, uvs, colors = [], [], [], []
    col = color or (1, 1, 1, 1)
    n_rings = len(rings)
    for ri, (c, rx, ry) in enumerate(rings):
        cx, cy, cz = c
        v_coord = ri / max(1, n_rings - 1)
        for j in range(segments):
            a = 2.0 * math.pi * j / segments
            verts.append((cx + math.cos(a) * rx, cy + math.sin(a) * ry, cz))
            uvs.append((j / float(segments), v_coord))
            colors.append(col)
    for ri in range(n_rings - 1):
        for j in range(segments):
            nj = (j + 1) % segments
            a0 = ri * segments + j
            a1 = ri * segments + nj
            b0 = (ri + 1) * segments + j
            b1 = (ri + 1) * segments + nj
            faces.append((a0, b0, b1, a1))
    if cap_bottom:
        c0 = len(verts)
        verts.append(rings[0][0])
        uvs.append((0.5, 0.0))
        colors.append(col)
        for j in range(segments):
            faces.append((c0, (j + 1) % segments, j))
    if cap_top:
        c1 = len(verts)
        verts.append(rings[-1][0])
        uvs.append((0.5, 1.0))
        colors.append(col)
        base = (n_rings - 1) * segments
        for j in range(segments):
            faces.append((c1, base + j, base + (j + 1) % segments))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def person_mesh(name, jacket, seed):
    """Anatomically proportioned Blender 3D alpine race spectator with articulated limbs, parka, backpack & sunglasses."""
    rng = random.Random(seed)
    parts = []
    h = rng.uniform(1.66, 1.84)
    pose = seed % 3  # 0: relaxed watching, 1: cheering right arm high, 2: filming with phone / both hands up
    # Subtle natural muted outdoor fabric tint variation so spectators look authentic, not plastic toys
    j_tint = (rng.uniform(0.76, 0.96), rng.uniform(0.76, 0.96), rng.uniform(0.78, 0.96), 1.0)
    p_tint = (rng.uniform(0.78, 0.96), rng.uniform(0.80, 0.96), rng.uniform(0.84, 1.0), 1.0)

    # 1. Anatomically lofted articulated legs (hiking boot -> ankle -> calf -> bent knee -> thigh -> hip)
    for side in (-1, 1):
        sx = side * 0.115
        fwd = 0.025 if side == 1 else -0.020
        # Sculpted hiking boot (heel + arch + toe box)
        parts.append(loft_profile([
            ((sx, fwd - 0.03, 0.00), 0.056, 0.115),
            ((sx, fwd + 0.02, 0.04), 0.058, 0.125),
            ((sx, fwd + 0.01, 0.09), 0.052, 0.088),
            ((sx, fwd - 0.01, 0.14), 0.048, 0.058),
        ], MAT["pants"], segments=12, color=(0.24, 0.21, 0.19, 1)))
        # Articulated trouser leg with natural knee bend
        parts.append(loft_profile([
            ((sx, fwd - 0.01, 0.13), 0.052, 0.056),
            ((sx, fwd + 0.005, h * 0.17), 0.064, 0.068),
            ((sx, fwd + 0.035, h * 0.28), 0.062, 0.066),  # knee slightly forward
            ((sx * 0.95, fwd * 0.5, h * 0.40), 0.082, 0.088),  # thigh
            ((sx * 0.85, 0.0, h * 0.49), 0.092, 0.095),  # hip joint
        ], MAT["pants"], segments=12, color=p_tint))

    # 2. Continuously lofted outdoor alpine shell jacket (pelvis -> waist -> ribcage -> broad shoulders -> windbreaker collar)
    parts.append(loft_profile([
        ((0, -0.005, h * 0.46), 0.175, 0.115),   # jacket hem
        ((0,  0.005, h * 0.54), 0.162, 0.110),   # tapered waist
        ((0,  0.015, h * 0.64), 0.195, 0.132),   # chest / ribcage
        ((0,  0.010, h * 0.74), 0.228, 0.125),   # broad athletic shoulders
        ((0,  0.000, h * 0.79), 0.145, 0.098),   # trapezius / upper yoke
        ((0,  0.000, h * 0.825), 0.082, 0.082),  # high windbreaker collar
    ], jacket, segments=16, color=j_tint))

    # Draped jacket hood + outdoor alpine daypack on back (adds rich real-world silhouette!)
    parts.append(loft_profile([
        ((0, -0.11, h * 0.77), 0.11, 0.06),
        ((0, -0.14, h * 0.81), 0.10, 0.055),
        ((0, -0.09, h * 0.84), 0.08, 0.045),
    ], jacket, segments=10, color=(j_tint[0] * 0.85, j_tint[1] * 0.85, j_tint[2] * 0.85, 1)))
    parts.append(loft_profile([
        ((0, -0.155, h * 0.53), 0.125, 0.065),
        ((0, -0.175, h * 0.61), 0.145, 0.085),
        ((0, -0.165, h * 0.71), 0.132, 0.075),
        ((0, -0.135, h * 0.76), 0.095, 0.050),
    ], MAT["pants"], segments=12, color=(0.28, 0.30, 0.34, 1)))

    # 3. Articulated arms with deltoid shoulder, bent elbow, forearm & gloved hand
    for side in (-1, 1):
        sh = (side * 0.215, 0.005, h * 0.745)
        if pose == 1 and side == 1:
            el = (side * 0.32, 0.06, h * 0.84)
            wr = (side * 0.29, 0.10, h * 0.97)
        elif pose == 2:
            el = (side * 0.26, 0.11, h * 0.68)
            wr = (side * 0.12, 0.24, h * 0.79)
        else:
            el = (side * 0.265, -0.02, h * 0.62)
            wr = (side * 0.225, 0.08, h * 0.51)
        parts.append(tube_part(sh, el, 0.062, 0.050, jacket, segments=10, color=j_tint))
        parts.append(tube_part(el, wr, 0.048, 0.036, jacket, segments=10, color=j_tint))
        # Sculpted gloved hand
        parts.append(loft_profile([
            ((wr[0], wr[1], wr[2] - 0.02), 0.034, 0.028),
            ((wr[0], wr[1] + 0.02, wr[2] + 0.01), 0.038, 0.036),
            ((wr[0], wr[1] + 0.03, wr[2] + 0.04), 0.028, 0.024),
        ], MAT["pants"], segments=8, color=(0.22, 0.22, 0.24, 1)))

    # 4. Anatomically lofted neck + sculpted human head (jaw -> chin -> cheekbones/nose -> cranium) + sunglasses + cuffed beanie
    parts.append(loft_profile([
        ((0, 0.000, h * 0.805), 0.058, 0.058),   # neck base
        ((0, 0.005, h * 0.845), 0.052, 0.055),   # upper neck
        ((0, 0.024, h * 0.865), 0.064, 0.084),   # jaw & chin forward
        ((0, 0.022, h * 0.905), 0.082, 0.098),   # cheeks & nose plane
        ((0, 0.012, h * 0.945), 0.086, 0.102),   # brow & forehead
        ((0, 0.000, h * 0.985), 0.072, 0.086),   # upper cranium
    ], MAT["skin"], segments=14, color=(0.94, 0.88, 0.84, 1)))
    # Subtle sculpted nose bridge
    parts.append(tube_part((0, 0.108, h * 0.922), (0, 0.122, h * 0.896), 0.012, 0.015, MAT["skin"], segments=6))
    # Wrap-around dark alpine sports sunglasses
    parts.append(loft_profile([
        ((0, 0.082, h * 0.916), 0.084, 0.026),
        ((0, 0.088, h * 0.934), 0.086, 0.028),
    ], MAT["pants"], segments=12, color=(0.08, 0.09, 0.11, 1)))
    # Ribbed alpine knit beanie with folded cuff
    parts.append(loft_profile([
        ((0, -0.002, h * 0.942), 0.095, 0.110),  # folded cuff bottom
        ((0, -0.004, h * 0.966), 0.096, 0.111),  # folded cuff top
        ((0, -0.008, h * 0.996), 0.086, 0.098),  # dome
        ((0, -0.012, h * 1.022), 0.048, 0.054),  # crown
    ], MAT["pants"], segments=14, color=(0.20, 0.24, 0.28, 1)))

    return combine(name, [pt for pt in parts if pt is not None])

def build_roots(track):
    rpts = [(-2.0, -0.10, -0.02), (-1.1, 0.14, 0.04), (0.0, -0.08, 0.055),
            (1.1, 0.12, 0.035), (2.0, -0.08, -0.02)]
    rparts = []
    for k in range(len(rpts) - 1):
        r0 = 0.068 - 0.008 * abs(k - 1.5)
        r1 = 0.068 - 0.008 * abs(k - 0.5)
        rparts.append(tube_part(rpts[k], rpts[k + 1], r0, r1, MAT["bark"], segments=8,
                                color=(0.72, 0.66, 0.58, 1)))
    base = combine("RootBase", [pt for pt in rparts if pt is not None])
    base.hide_viewport = True
    base.hide_render = True
    for i in range(46):
        s = RNG.uniform(20, track.finishS - 20)
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        p = smp["pos"]
        base_y = float(p[1]) + smp["ramp"]
        obj = bpy.data.objects.new("Root_%03d" % i, base.data)
        COL.objects.link(obj)
        obj.location = (float(p[0]), -float(p[2]), base_y + 0.035)
        angle = math.atan2(-smp["right"][2], smp["right"][0])
        obj.rotation_euler = (0, 0, angle)
        sc = RNG.uniform(0.55, 0.9) * (hw / 2.2)
        obj.scale = (sc, 1.0, 1.0)


def build_crowd(track):
    meshes = [person_mesh("PersonA", MAT["jacket1"], 1),
              person_mesh("PersonB", MAT["jacket2"], 2),
              person_mesh("PersonC", MAT["jacket3"], 3)]
    for m in meshes:
        m.hide_viewport = True
        m.hide_render = True
    count = 0
    for area in [(track.finishS - 12, track.finishS + 6), (track.startS - 4, track.startS + 8)]:
        for i in range(28):
            s = RNG.uniform(area[0], area[1])
            smp = track.sample(s)
            hw = smp["width"] * 0.5
            side = -1 if RNG.random() < 0.5 else 1
            lat = side * (hw + RNG.uniform(3.0, 7.0))
            mesh = meshes[RNG.randrange(0, 3)]
            obj = bpy.data.objects.new("Crowd_%04d" % count, mesh.data)
            COL.objects.link(obj)
            place_instance(obj, s, lat, -0.02, track, RNG.uniform(0.92, 1.06))
            count += 1
    print("CROWD", count)


def build_flags(track):
    # start gate flags
    build_flag(track, 8.0, -(track.sample(8.0)["width"] * 0.5 + 1.6), 4.5,
               "Flag_Start_L", (0.9, 0.08, 0.02))
    build_flag(track, 8.0, (track.sample(8.0)["width"] * 0.5 + 1.6), 4.5,
               "Flag_Start_R", (0.9, 0.35, 0.03))
    # finish flags
    s = track.finishS - 4
    smp = track.sample(s)
    hw = smp["width"] * 0.5
    build_flag(track, s, -(hw + 2.8), 4.2, "Flag_Finish_L", (0.9, 0.08, 0.02))
    build_flag(track, s, hw + 2.8, 4.2, "Flag_Finish_R", (0.9, 0.35, 0.03))




def build_horizon_range(track):
    """Grounded distant alpine mountain ridges encircling the valley without floating gaps."""
    mid = track.sample(track.total * 0.5)["pos"]
    cx, cy = float(mid[0]), float(-mid[2])
    verts, faces, uvs, colors = [], [], [], []
    segs = 96
    # Inner base sits far below the lowest terrain (-240m) so it is always grounded;
    # peaks rise smoothly to 190..310m; outer skirt drops back down behind the peaks.
    rings = [
        (290.0, -240.0, 0.0),
        (355.0,  115.0, 1.0),
        (420.0, -240.0, 0.0),
    ]
    for ri, (rad, base_h, peak_scale) in enumerate(rings):
        for si in range(segs):
            a = 2.0 * math.pi * si / segs
            ridge = (math.sin(a * 4.0 + 0.5) * 62.0 +
                     math.cos(a * 9.0 - 1.2) * 38.0 +
                     math.sin(a * 17.0 + 2.1) * 18.0 +
                     math.cos(a * 29.0) * 8.0)
            z = base_h + peak_scale * max(10.0, ridge + 85.0)
            # Match overall downhill elevation gradient of the course
            z -= math.sin(a) * 65.0
            x = cx + math.cos(a) * rad * 1.15
            y = cy + math.sin(a) * (rad * 2.75)
            verts.append((x, y, z))
            uvs.append((si / segs * 16.0, ri * 0.5))
            if ri == 1 and z > 195.0:
                snow = clampf((z - 195.0) / 55.0, 0.0, 1.0)
                col = (0.42 + 0.48 * snow, 0.46 + 0.44 * snow, 0.54 + 0.38 * snow, 1.0)
            elif ri == 1:
                col = (0.26, 0.32, 0.38, 1.0)
            else:
                col = (0.14, 0.19, 0.18, 1.0)
            colors.append(col)
    for ri in range(len(rings) - 1):
        for si in range(segs):
            ns = (si + 1) % segs
            a = ri * segs + si
            b = ri * segs + ns
            c = (ri + 1) * segs + ns
            d = (ri + 1) * segs + si
            faces.append((a, b, c, d))
    obj = mesh_object("HorizonRange", verts, faces, uvs, colors, MAT["terrain"],
                      smooth=True, collection=COL)
    obj["mtb_chunk"] = -999
    print("HORIZON range built")


def build_jump_markers(track):
    """High-visibility wooden kicker lip edging and orange launch beacons on every jump."""
    parts = []
    for ji, j in enumerate(track.jumps):
        s_lip = j["sLip"]
        smp = track.sample(s_lip)
        hw = smp["width"] * 0.5
        yaw = math.atan2(-smp["tan"][0], -smp["tan"][2])
        rot = Matrix.Rotation(yaw, 4, "Z")
        for side in (-1.0, 1.0):
            lat = side * (hw + 0.55)
            p = smp["pos"] + smp["right"] * lat
            h = smp["pos"][1] + lat * math.tan(smp["bank"]) + smp["ramp"]
            loc = Matrix.Translation((float(p[0]), float(-p[2]), float(h)))
            xf = loc @ rot
            # Angled launch beacon post + high-vis orange chevron board
            post = cylinder_part((0, 0, 0), 0.065, 0.055, 1.95, MAT["post"], segments=6)
            cap = box_part((0, 0, 1.72), (0.36, 0.10, 0.42), MAT["orange"])
            stripe = box_part((0, 0.055, 1.72), (0.26, 0.02, 0.12), MAT["white"])
            for raw in (post, cap, stripe):
                verts = [tuple(xf @ Vector(v)) for v in raw["verts"]]
                parts.append(part(verts, raw["faces"], raw["mat"], raw["uvs"], raw["colors"],
                                  raw["smooth"]))
        # Wooden kicker edge plank across the lip
        p_mid = smp["pos"]
        h_mid = smp["pos"][1] + smp["ramp"]
        xf_mid = Matrix.Translation((float(p_mid[0]), float(-p_mid[2]), float(h_mid - 0.03))) @ rot
        plank = box_part((0, 0, 0), (smp["width"] * 0.96, 0.32, 0.10), MAT["wood"])
        verts = [tuple(xf_mid @ Vector(v)) for v in plank["verts"]]
        parts.append(part(verts, plank["faces"], plank["mat"], plank["uvs"], plank["colors"],
                          plank["smooth"]))
    if parts:
        combine("JumpMarkers", parts)
    print("JUMP markers", len(track.jumps))



def build_canyon_and_creek(track):
    # Zone 3 (1000..1470m): Dramatic towering terracotta Red-Rock Canyon cliff walls flanking the trail
    canyon_mat = make_material("CanyonRock", tex="rock", normal_tex="rock_n",
                               base=(0.88, 0.38, 0.20, 1.0), roughness=0.92)
    cliff_meshes = [
        combine("CanyonCliffA", [
            sculpted_rock_part((0, 0, 5.5), (5.4, 4.4, 7.8), canyon_mat, subdivisions=3,
                               seed=91, color=(0.88, 0.44, 0.25, 1.0), strata=0.22),
            sculpted_rock_part((2.3, -1.4, 2.2), (3.9, 3.3, 3.8), canyon_mat, subdivisions=2,
                               seed=92, color=(0.72, 0.32, 0.18, 1.0), strata=0.18),
        ]),
        combine("CanyonCliffB", [
            sculpted_rock_part((0, 0, 7.2), (6.6, 4.9, 9.8), canyon_mat, subdivisions=3,
                               seed=97, color=(0.84, 0.40, 0.23, 1.0), strata=0.24),
            sculpted_rock_part((-2.6, 1.6, 3.0), (4.4, 3.6, 4.5), canyon_mat, subdivisions=2,
                               seed=98, color=(0.68, 0.30, 0.16, 1.0), strata=0.18),
        ]),
    ]
    canyon_count = 0
    for s in np.arange(1005.0, 1475.0, 15.0):
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        for side in (-1, 1):
            lat = side * (hw + RNG.uniform(5.2, 10.5))
            mesh_obj = cliff_meshes[canyon_count % 2]
            inst = bpy.data.objects.new(f"CanyonCliff_{canyon_count:03d}", mesh_obj.data)
            COL.objects.link(inst)
            place_instance(inst, float(s), lat, -1.8, track, scale=RNG.uniform(0.95, 1.55))
            canyon_count += 1
    for m in cliff_meshes:
        bpy.data.objects.remove(m, do_unlink=True)

    # Zone 4 (1558..1632m): Shimmering Alpine Creek Crossing cutting diagonally across the valley trail
    water_mat = make_material("CreekWater", base=(0.14, 0.46, 0.54, 1.0), roughness=0.14, metallic=0.12)
    verts, faces, uvs, colors = [], [], [], []
    ss = np.arange(1558.0, 1633.0, 3.0)
    lats = np.linspace(-18.0, 18.0, 13)
    for s in ss:
        smp = track.sample(float(s))
        for lat in lats:
            p = smp["pos"] + smp["right"] * float(lat)
            h_tr = terrain_h(track, float(s), float(lat))
            # Slightly above trail surface in the creek bed (0.04m) for visible glossy mountain stream
            w_h = h_tr + 0.045 - 0.015 * math.sin(float(s) * 0.4 + float(lat) * 0.3)
            verts.append((float(p[0]), float(-p[2]), float(w_h)))
            uvs.append((float(lat) * 0.2, float(s) * 0.2))
            foam = 0.72 + 0.28 * (0.5 + 0.5 * math.sin(float(s) * 1.1 + float(lat) * 0.8))
            colors.append((0.75 * foam, 0.95 * foam, 1.0 * foam, 1.0))
    nl = len(lats)
    for si in range(len(ss) - 1):
        for li in range(nl - 1):
            a = si * nl + li
            faces.append((a, a + 1, a + nl + 1, a + nl))
    creek_obj = mesh_object("AlpineCreek", verts, faces, uvs, colors, water_mat, smooth=True, collection=COL)
    creek_obj["mtb_chunk"] = 16
    print("CANYON cliffs", canyon_count, "+ AlpineCreek crossing")



def build_biome_landmarks(track):
    """Constantly changing biome-specific roadside landmarks along the 1.9km descent."""
    parts_count = 0
    # 1. Zone 0 (Alpine Summit 30..430m): orange/black alpine snow stakes + refuge cabin at s=145m
    for s in np.arange(35.0, 435.0, 45.0):
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        for side in (-1.0, 1.0):
            lat = side * (hw + 2.4)
            p = smp["pos"] + smp["right"] * lat
            z0 = terrain_h(track, float(s), lat)
            pole = cylinder_part((p[0], -p[2], z0 + 0.9), 0.045, 0.04, 1.9, MAT["wood"],
                                 segments=6, color=(0.95, 0.36, 0.06, 1.0))
            tip = cylinder_part((p[0], -p[2], z0 + 1.75), 0.052, 0.052, 0.25, MAT["wood"],
                                segments=6, color=(0.08, 0.08, 0.10, 1.0))
            obj = combine("SnowStake_%d_%s" % (int(s), "L" if side < 0 else "R"), [pole, tip])
            obj["mtb_chunk"] = int(s // 100)
            parts_count += 1

    # Alpine Refuge Cabin at s=145m, right side
    smp_cab = track.sample(145.0)
    cab_lat = smp_cab["width"] * 0.5 + 8.5
    cab_p = smp_cab["pos"] + smp_cab["right"] * cab_lat
    cab_z = terrain_h(track, 145.0, cab_lat)
    cab_parts = [
        box_part((cab_p[0], -cab_p[2], cab_z + 1.3), (4.2, 3.4, 2.6), MAT["wood"], color=(0.48, 0.34, 0.22, 1.0)),
        box_part((cab_p[0], -cab_p[2], cab_z + 2.85), (4.8, 4.0, 0.45), MAT["terrain"], color=(0.92, 0.95, 0.98, 1.0)),
        box_part((cab_p[0] - 1.6, -cab_p[2], cab_z + 1.4), (0.9, 1.1, 0.9), MAT["banner"], color=(1.0, 0.72, 0.24, 1.0)),
    ]
    cab = combine("AlpineCabin", cab_parts)
    cab["mtb_chunk"] = 1
    parts_count += 1

    # 2. Zone 1 (Pine Forest 500..940m): fallen mossy timber logs beside the trail
    for s in (530.0, 665.0, 790.0, 915.0):
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        side = -1.0 if int(s) % 2 == 0 else 1.0
        lat = side * (hw + 3.8)
        p = smp["pos"] + smp["right"] * lat
        z0 = terrain_h(track, s, lat)
        log = cylinder_part((p[0], -p[2], z0 + 0.32), 0.36, 0.28, 4.6, MAT["bark"],
                            segments=8, color=(0.34, 0.42, 0.24, 1.0))
        obj = combine("MossyLog_%d" % int(s), [log])
        obj.rotation_euler = (math.radians(82), 0.0, math.radians(25 * side))
        obj["mtb_chunk"] = int(s // 100)
        parts_count += 1

    # 3. Zone 2 (Red-Rock Canyon 1040..1440m): canyon trail totem posts
    for s in np.arange(1050.0, 1440.0, 75.0):
        smp = track.sample(float(s))
        hw = smp["width"] * 0.5
        for side in (-1.0, 1.0):
            lat = side * (hw + 2.8)
            p = smp["pos"] + smp["right"] * lat
            z0 = terrain_h(track, float(s), lat)
            post = cylinder_part((p[0], -p[2], z0 + 1.3), 0.11, 0.09, 2.7, MAT["wood"],
                                 segments=7, color=(0.56, 0.30, 0.16, 1.0))
            cap = box_part((p[0], -p[2], z0 + 2.55), (0.65, 0.16, 0.40), MAT["banner"],
                           color=(0.96, 0.48, 0.12, 1.0))
            obj = combine("CanyonTotem_%d_%s" % (int(s), "L" if side < 0 else "R"), [post, cap])
            obj["mtb_chunk"] = int(s // 100)
            parts_count += 1

    # 4. Zone 3 (Finish Arena 1760..1890m): festival paddock tents & sponsor flags
    for idx, s in enumerate((1775.0, 1815.0, 1855.0)):
        smp = track.sample(s)
        hw = smp["width"] * 0.5
        side = -1.0 if idx % 2 == 0 else 1.0
        lat = side * (hw + 6.2)
        p = smp["pos"] + smp["right"] * lat
        z0 = terrain_h(track, s, lat)
        tcol = [(0.92, 0.24, 0.14, 1.0), (0.12, 0.72, 0.88, 1.0), (0.96, 0.64, 0.12, 1.0)][idx]
        tent = [
            box_part((p[0], -p[2], z0 + 1.4), (3.4, 3.4, 0.28), MAT["banner"], color=tcol),
            cylinder_part((p[0] - 1.4, -p[2] - 1.4, z0 + 0.7), 0.06, 0.06, 1.5, MAT["metal"]),
            cylinder_part((p[0] + 1.4, -p[2] - 1.4, z0 + 0.7), 0.06, 0.06, 1.5, MAT["metal"]),
            cylinder_part((p[0] - 1.4, -p[2] + 1.4, z0 + 0.7), 0.06, 0.06, 1.5, MAT["metal"]),
            cylinder_part((p[0] + 1.4, -p[2] + 1.4, z0 + 0.7), 0.06, 0.06, 1.5, MAT["metal"]),
        ]
        obj = combine("FinishTent_%d" % idx, tent)
        obj["mtb_chunk"] = int(s // 100)
        parts_count += 1
    print("BIOME landmarks built:", parts_count)

def main():
    global COL
    bpy.ops.wm.read_factory_settings(use_empty=True)
    COL = get_collection("World")
    make_materials()
    track = Track()
    track.write_bin()
    build_terrain(track)
    build_trail(track)
    obstacles = []
    obstacles += build_trees(track)
    obstacles += build_rocks(track)
    build_foliage(track)
    build_start_gate(track)
    build_course_tape(track)
    build_checkpoint_gates(track)
    build_finish(track)
    build_signs(track)
    build_bridge(track)
    build_wallride(track)
    build_logdrop(track)
    build_crowd(track)
    build_flags(track)
    build_jump_markers(track)
    build_canyon_and_creek(track)
    build_biome_landmarks(track)
    write_obstacles(obstacles)
    # High-detail VR subdivision & organic rock/terrain displacement pass
    tex_rock = bpy.data.textures.new("RockDispTex", type="VORONOI")
    tex_rock.noise_scale = 0.85
    tex_terr = bpy.data.textures.new("TerrDispTex", type="CLOUDS")
    tex_terr.noise_scale = 1.6
    tex_terr.noise_depth = 3

    processed_meshes = set()
    for obj in list(COL.objects):
        if obj.type != "MESH" or obj.hide_render:
            continue
        if obj.data.name in processed_meshes:
            continue
        nm = obj.name
        is_terr = nm.startswith("terrain_")
        is_trail = nm.startswith("trail_")
        is_cliff = nm.startswith("CanyonCliff")
        is_rock = nm.startswith("RockA") or nm.startswith("RockB") or nm.startswith("RockC")
        is_person = nm.startswith("PersonA") or nm.startswith("PersonB") or nm.startswith("PersonC")
        is_hero = nm in ("StartGate", "FinishArch", "BridgeDeck", "Wallride", "LogDrop", "AlpineCreek")
        if not (is_terr or is_trail or is_cliff or is_rock or is_person or is_hero):
            continue
        processed_meshes.add(obj.data.name)
        sub = obj.modifiers.new("SubSurf", "SUBSURF")
        sub.subdivision_type = "CATMULL_CLARK"
        if is_terr or is_trail or is_cliff or is_rock or is_person:
            sub.levels = 2
            sub.render_levels = 2
        else:
            sub.levels = 1
            sub.render_levels = 1

        if is_cliff or is_rock:
            disp = obj.modifiers.new("RockDisp", "DISPLACE")
            disp.texture = tex_rock
            disp.texture_coords = "LOCAL"
            disp.strength = 0.28 if is_cliff else 0.08
        elif is_terr:
            disp = obj.modifiers.new("TerrDisp", "DISPLACE")
            disp.texture = tex_terr
            disp.texture_coords = "GLOBAL"
            disp.direction = "Z"
            disp.strength = 0.16

        depsgraph = bpy.context.evaluated_depsgraph_get()
        eval_obj = obj.evaluated_get(depsgraph)
        eval_mesh = bpy.data.meshes.new_from_object(eval_obj)
        bm_tmp = bmesh.new()
        bm_tmp.from_mesh(eval_mesh)
        bm_tmp.to_mesh(obj.data)
        bm_tmp.free()
        obj.data.update()
        bpy.data.meshes.remove(eval_mesh)
        obj.modifiers.clear()

    objs = [o for o in COL.objects if not o.hide_render]
    print("WORLD OBJECTS", len(objs))
    export_glb(os.path.join(MODELDIR, "world.glb"), objs)
    print("WORLD_DONE")


if __name__ == "__main__":
    main()
