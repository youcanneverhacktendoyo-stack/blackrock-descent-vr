"""Build and export a realistic, sculpted Blender bmesh first-person DH MTB cockpit with animations."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import math
import bpy
import bmesh
import numpy as np
from mathutils import Vector, Matrix, Quaternion

from common import (MODELDIR, TEXDIR, get_collection, make_material, export_glb, srgb_to_linear)
import worldgen
from worldgen import part, combine, cylinder_part, quad_part, icosphere_part

COL = None
MAT = {}


def make_materials():
    global MAT
    MAT["paint"] = make_material("BikePaint", tex="bike_paint", base=(0.14, 0.16, 0.18, 1),
                                 roughness=0.22, metallic=0.62)
    MAT["metal"] = make_material("BikeMetal", tex="metal", roughness=0.20, metallic=0.95)
    MAT["kashima"] = make_material("BikeKashima", base=(0.76, 0.54, 0.19, 1), roughness=0.14,
                                   metallic=0.96)
    MAT["rubber"] = make_material("BikeRubber", tex="rubber", roughness=0.88)
    MAT["glove"] = make_material("BikeGlove", tex="glove", base=(0.16, 0.17, 0.18, 1), roughness=0.84)
    MAT["dark"] = make_material("BikeDark", base=(0.026, 0.028, 0.033, 1), roughness=0.46,
                                metallic=0.35)
    MAT["carbon"] = make_material("BikeCarbon", base=(0.045, 0.049, 0.055, 1), roughness=0.28,
                                  metallic=0.34)
    MAT["orange"] = make_material("BikeOrange", base=(0.82, 0.27, 0.04, 1), roughness=0.24,
                                  metallic=0.68)
    MAT["screen"] = make_material("BikeScreen", base=(0.06, 0.55, 0.48, 1), roughness=0.14,
                                  metallic=0.1, emissive=(0.12, 0.85, 0.72))
    MAT["logo"] = make_material("BikeLogo", tex="logo", alpha_clip=True, double_sided=True,
                                roughness=0.5)
    MAT["skin"] = make_material("BikeSkin", base=(0.42, 0.28, 0.20, 1), roughness=0.75)


def bm_to_part(bm, mat, uv_scale=4.0, smooth=True, color=None):
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    verts = [(v.co.x, v.co.y, v.co.z) for v in bm.verts]
    faces = [tuple(v.index for v in f.verts) for f in bm.faces]
    uvs = []
    for f in bm.faces:
        n = f.normal
        for v in f.verts:
            if abs(n.z) >= abs(n.x) and abs(n.z) >= abs(n.y):
                uvs.append((v.co.x * uv_scale, v.co.y * uv_scale))
            elif abs(n.x) >= abs(n.y):
                uvs.append((v.co.y * uv_scale, v.co.z * uv_scale))
            else:
                uvs.append((v.co.x * uv_scale, v.co.z * uv_scale))
    colors = [color or (1, 1, 1, 1)] * len(verts)
    bm.free()
    return part(verts, faces, mat, uvs, colors, smooth=smooth)


def beveled_block(center, size, mat, bevel_w=0.006, segs=3, rot_mat=None, uv_scale=4.0, color=None):
    """CNC-machined beveled 3D solid built with Blender bmesh.ops.bevel (no sharp Minecraft boxes!)."""
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    sx, sy, sz = size
    for v in bm.verts:
        v.co.x *= sx
        v.co.y *= sy
        v.co.z *= sz
    bw = min(bevel_w, min(sx, sy, sz) * 0.36)
    if bw > 1e-5:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bw, segments=segs,
                        affect='EDGES', clamp_overlap=True)
    if rot_mat is not None:
        bmesh.ops.transform(bm, matrix=rot_mat, verts=bm.verts)
    bmesh.ops.translate(bm, vec=Vector(center), verts=bm.verts)
    return bm_to_part(bm, mat, uv_scale=uv_scale, smooth=True, color=color)


def swept_tube(points, radii, mat, segments=16, cap_ends=True):
    """Smooth multi-segment curved hydroformed tube along a 3D polyline."""
    pts = [Vector(p) for p in points]
    if isinstance(radii, (int, float)):
        rads = [float(radii)] * len(pts)
    else:
        rads = [float(r) for r in radii]
    verts, faces, uvs, colors = [], [], [], []
    prev_n = None
    for i, (p, r) in enumerate(zip(pts, rads)):
        if i == 0:
            t = (pts[1] - pts[0]).normalized()
        elif i == len(pts) - 1:
            t = (pts[-1] - pts[-2]).normalized()
        else:
            t = (pts[i + 1] - pts[i - 1]).normalized()
        if prev_n is None:
            ref = Vector((0, 0, 1)) if abs(t.z) < 0.9 else Vector((1, 0, 0))
            n = t.cross(ref).normalized()
        else:
            n = (prev_n - t * prev_n.dot(t))
            if n.length < 1e-5:
                ref = Vector((0, 0, 1)) if abs(t.z) < 0.9 else Vector((1, 0, 0))
                n = t.cross(ref).normalized()
            else:
                n.normalize()
        b = t.cross(n).normalized()
        prev_n = n
        for j in range(segments):
            a = 2.0 * math.pi * j / segments
            v = p + (n * math.cos(a) + b * math.sin(a)) * r
            verts.append((v.x, v.y, v.z))
            uvs.append((j / segments * 2.0, i / max(1, len(pts) - 1) * 3.0))
            colors.append((1, 1, 1, 1))
    for i in range(len(pts) - 1):
        for j in range(segments):
            nj = (j + 1) % segments
            a0 = i * segments + j
            a1 = i * segments + nj
            b0 = (i + 1) * segments + j
            b1 = (i + 1) * segments + nj
            faces.append((a0, b0, b1, a1))
    if cap_ends and len(pts) >= 2:
        c0 = len(verts)
        verts.append((pts[0].x, pts[0].y, pts[0].z))
        uvs.append((0.5, 0.0))
        colors.append((1, 1, 1, 1))
        c1 = len(verts)
        verts.append((pts[-1].x, pts[-1].y, pts[-1].z))
        uvs.append((0.5, 1.0))
        colors.append((1, 1, 1, 1))
        base_end = (len(pts) - 1) * segments
        for j in range(segments):
            nj = (j + 1) % segments
            faces.append((c0, nj, j))
            faces.append((c1, base_end + j, base_end + nj))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def transform_part(p, mat4):
    verts = [tuple(mat4 @ Vector(v)) for v in p["verts"]]
    return part(verts, p["faces"], p["mat"], p["uvs"], p["colors"], p["smooth"])


def tube(p0, p1, r0, r1, mat, segments=16, color=None):
    p0 = Vector(p0)
    p1 = Vector(p1)
    d = p1 - p0
    length = d.length
    if length < 1e-6:
        return None
    z = Vector((0, 0, 1))
    axis = d.normalized()
    q = z.rotation_difference(axis)
    m = Matrix.Translation(p0) @ q.to_matrix().to_4x4()
    p = cylinder_part((0, 0, 0), r0, r1, length, mat, segments=segments, color=color)
    return transform_part(p, m)


def curved_cable(points, radius, mat, segments=8):
    return [swept_tube(points, radius, mat, segments=segments, cap_ends=False)]


def torus_xz(center, major_r, minor_r, mat, major_seg=48, minor_seg=14, color=None):
    """High-resolution smooth torus lying in the Y-Z plane (axle along X)."""
    cx, cy, cz = center
    verts, faces, uvs, colors = [], [], [], []
    for i in range(major_seg):
        a = 2 * math.pi * i / major_seg
        ca, sa = math.cos(a), math.sin(a)
        for j in range(minor_seg):
            b = 2 * math.pi * j / minor_seg
            r = major_r + math.cos(b) * minor_r
            x = cx + math.sin(b) * minor_r
            y = cy + ca * r
            z = cz + sa * r
            verts.append((x, y, z))
            uvs.append((i / major_seg * 8.0, j / minor_seg * 2.0))
            colors.append(color or (1, 1, 1, 1))
    for i in range(major_seg):
        ni = (i + 1) % major_seg
        for j in range(minor_seg):
            nj = (j + 1) % minor_seg
            a0 = i * minor_seg + j
            a1 = i * minor_seg + nj
            b0 = ni * minor_seg + j
            b1 = ni * minor_seg + nj
            faces.append((a0, b0, b1, a1))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def curved_fender(axle_center, radius, ang_start_deg, ang_end_deg, half_w, thick, mat, steps=18, x_segs=8):
    """Realistic curved DH mudguard wrapping concentrically over the 29" front tire."""
    cx, cy, cz = axle_center
    verts, faces, uvs, colors = [], [], [], []
    # Top and bottom surfaces of the curved fender
    for layer in range(2):
        r_off = thick * 0.5 if layer == 0 else -thick * 0.5
        for i in range(steps + 1):
            u = i / steps
            ang = math.radians(ang_start_deg + (ang_end_deg - ang_start_deg) * u)
            # Sleek tapered DH fender silhouette (wider at fork arch, sleek at front/rear tips)
            taper = 0.62 + 0.38 * math.sin(u * math.pi)
            hw = half_w * taper
            ca, sa = math.cos(ang), math.sin(ang)
            for j in range(x_segs + 1):
                v = (j / x_segs) * 2.0 - 1.0  # -1..1 across width
                x = cx + v * hw
                # Transverse dome curve hugs tire crown
                dome = -0.018 * (v * v) * taper
                rr = radius + r_off + dome
                y = cy + ca * rr
                z = cz + sa * rr
                verts.append((x, y, z))
                uvs.append((u * 2.0, j / x_segs))
                colors.append((1, 1, 1, 1))
    stride = x_segs + 1
    layer_sz = (steps + 1) * stride
    for i in range(steps):
        for j in range(x_segs):
            a0 = i * stride + j
            a1 = a0 + 1
            b0 = (i + 1) * stride + j
            b1 = b0 + 1
            # Outer surface
            faces.append((a0, b0, b1, a1))
            # Inner surface (flipped)
            c0 = layer_sz + a0
            c1 = layer_sz + a1
            d0 = layer_sz + b0
            d1 = layer_sz + b1
            faces.append((c0, c1, d1, d0))
    # Stitch outer edges
    for i in range(steps):
        for j in (0, x_segs):
            a0 = i * stride + j
            b0 = (i + 1) * stride + j
            c0 = layer_sz + a0
            d0 = layer_sz + b0
            if j == 0:
                faces.append((a0, c0, d0, b0))
            else:
                faces.append((a0, b0, d0, c0))
    return part(verts, faces, mat, uvs, colors, smooth=True)


def build_frame():
    parts = []
    # Smooth hydroformed carbon/alloy DH main triangle (20-segment curved tubes)
    parts.append(swept_tube([(0, -0.05, 0.84), (0, 0.18, 0.93), (0, 0.42, 0.99)],
                            [0.034, 0.037, 0.034], MAT["paint"], segments=20))
    parts.append(swept_tube([(0, 0.02, 0.87), (0, 0.34, 0.72), (0, 0.62, 0.54)],
                            [0.039, 0.042, 0.036], MAT["paint"], segments=20))
    parts.append(swept_tube([(0, 0.42, 0.98), (0, 0.53, 0.76), (0, 0.62, 0.54)],
                            [0.048, 0.044, 0.039], MAT["paint"], segments=20))
    parts.append(tube((0, -0.04, 0.84), (0, 0.02, 0.42), 0.038, 0.033, MAT["carbon"], segments=18))
    parts.append(tube((0, 0.02, 0.42), (0, 0.62, 0.54), 0.033, 0.030, MAT["carbon"], segments=16))

    # Tapered CNC headtube + sculpted beveled gusset
    parts.append(tube((0, 0.42, 1.03), (0, 0.50, 0.82), 0.049, 0.047, MAT["carbon"], segments=20))
    parts.append(beveled_block((0, 0.34, 0.88), (0.044, 0.14, 0.072), MAT["paint"], bevel_w=0.016, segs=3))

    # Rear coil shock + real helical orange coil spring + Kashima piggyback reservoir
    parts.append(tube((0, 0.07, 0.72), (0, 0.37, 0.66), 0.021, 0.021, MAT["dark"], segments=14))
    coil_pts = []
    n_turns = 6.5
    coil_steps = 52
    for i in range(coil_steps + 1):
        u = i / coil_steps
        ang = u * n_turns * 2.0 * math.pi
        cy = 0.12 + u * 0.20
        cz = 0.71 - u * 0.042
        r_c = 0.029
        coil_pts.append((math.cos(ang) * r_c, cy, cz + math.sin(ang) * r_c))
    parts.append(swept_tube(coil_pts, 0.0068, MAT["orange"], segments=10, cap_ends=True))
    # Shock preload collar & Kashima piggyback reservoir
    parts.append(tube((0, 0.10, 0.715), (0, 0.125, 0.710), 0.033, 0.033, MAT["metal"], segments=16))
    parts.append(tube((0.034, 0.23, 0.72), (0.034, 0.35, 0.70), 0.016, 0.016, MAT["kashima"], segments=14))

    # Bottom bracket shell
    parts.append(tube((-0.075, 0.02, 0.42), (0.075, 0.02, 0.42), 0.056, 0.056, MAT["dark"], segments=18))

    # Ergonomic contoured DH saddle (beveled sculpted profile, not a flat slab)
    parts.append(beveled_block((0, -0.06, 0.90), (0.122, 0.25, 0.034), MAT["dark"], bevel_w=0.014, segs=3))
    parts.append(tube((0, -0.08, 0.87), (0, -0.05, 0.89), 0.018, 0.016, MAT["metal"], segments=12))

    # Top tube racing stripe & rubber fork-bumper pads
    parts.append(swept_tube([(0, 0.08, 0.902), (0, 0.20, 0.945), (0, 0.32, 0.976)],
                            [0.012, 0.014, 0.011], MAT["orange"], segments=10))
    for s in (-1, 1):
        parts.append(beveled_block((s * 0.046, 0.37, 0.94), (0.018, 0.055, 0.042), MAT["rubber"], bevel_w=0.006, segs=2))

    # Internal routed hydraulic & derailleur cable loops entering headtube
    parts.extend(curved_cable([(0.05, 0.44, 1.01), (0.12, 0.36, 0.97), (0.11, 0.26, 0.92), (0.08, 0.16, 0.87)],
                              0.0065, MAT["dark"], segments=8))
    parts.extend(curved_cable([(-0.05, 0.44, 1.01), (-0.11, 0.34, 0.96), (-0.10, 0.24, 0.91), (-0.07, 0.15, 0.86)],
                              0.0065, MAT["dark"], segments=8))
    return combine("Frame", parts)


def build_steer():
    steer = bpy.data.objects.new("SteerPivot", None)
    steer.empty_display_type = "PLAIN_AXES"
    COL.objects.link(steer)
    steer.location = (0, 0.42, 1.00)

    parts = []
    # Direct-mount CNC beveled stem + chamfered alloy faceplate + titanium bolts
    parts.append(beveled_block((0, 0.045, 0.005), (0.062, 0.095, 0.044), MAT["carbon"], bevel_w=0.010, segs=3))
    parts.append(beveled_block((0, 0.085, 0.012), (0.068, 0.024, 0.048), MAT["metal"], bevel_w=0.007, segs=3))
    for sx in (-0.022, 0.022):
        for sz in (-0.004, 0.024):
            parts.append(tube((sx, 0.092, sz), (sx, 0.103, sz), 0.0052, 0.0052, MAT["kashima"], segments=10))

    # Sleek chamfered GPS / Trail Telemetry Computer
    parts.append(beveled_block((0, 0.048, 0.040), (0.070, 0.094, 0.018), MAT["dark"], bevel_w=0.005, segs=3))
    parts.append(beveled_block((0, 0.048, 0.049), (0.056, 0.076, 0.004), MAT["screen"], bevel_w=0.001, segs=2))
    parts.append(beveled_block((0, 0.006, 0.044), (0.072, 0.012, 0.014), MAT["orange"], bevel_w=0.004, segs=2))

    # Ergonomic swept riser carbon handlebars (continuous smooth swept tube!)
    bar_pts = [
        (-0.39, 0.048, 0.038),
        (-0.24, 0.070, 0.032),
        (-0.105, 0.080, 0.010),
        (0.0, 0.082, 0.010),
        (0.105, 0.080, 0.010),
        (0.24, 0.070, 0.032),
        (0.39, 0.048, 0.038),
    ]
    bar_rads = [0.0155, 0.0165, 0.0185, 0.0195, 0.0185, 0.0165, 0.0155]
    parts.append(swept_tube(bar_pts, bar_rads, MAT["carbon"], segments=18))

    for s in (-1, 1):
        # Ribbed lock-on rubber grips with anodized orange lock rings + bar-end plugs
        parts.append(tube((s * 0.275, 0.065, 0.034), (s * 0.392, 0.048, 0.038),
                          0.021, 0.021, MAT["rubber"], segments=18))
        for k in range(8):
            u = k / 7.0
            rx = s * (0.288 + u * 0.092)
            ry = 0.063 - u * 0.014
            rz = 0.0345 + u * 0.0032
            parts.append(tube((rx, ry, rz), (rx + s * 0.006, ry - 0.001, rz),
                              0.0225, 0.0225, MAT["rubber"], segments=16))
        # Inner & outer anodized orange lock-on collars
        parts.append(tube((s * 0.268, 0.066, 0.0335), (s * 0.280, 0.064, 0.034),
                          0.0225, 0.0225, MAT["orange"], segments=16))
        parts.append(tube((s * 0.388, 0.0485, 0.0378), (s * 0.398, 0.047, 0.0382),
                          0.0225, 0.0210, MAT["orange"], segments=16))
        # Hydraulic brake master cylinder reservoir & clamp (sculpted beveled alloy)
        parts.append(beveled_block((s * 0.245, 0.098, 0.040), (0.042, 0.056, 0.026), MAT["dark"], bevel_w=0.007, segs=3))
        parts.append(tube((s * 0.232, 0.069, 0.033), (s * 0.256, 0.067, 0.034), 0.020, 0.020, MAT["metal"], segments=14))
        # Hydraulic brake hose sweeping smoothly from master cylinder to fork crown
        parts.extend(curved_cable([
            (s * 0.228, 0.115, 0.038),
            (s * 0.165, 0.145, 0.010),
            (s * 0.105, 0.115, -0.065),
            (s * 0.065, 0.065, -0.145),
        ], 0.0052, MAT["dark"], segments=8))

    bar = combine("BarAssembly", parts)
    bar.parent = steer

    # Left & Right animated ergonomic hydraulic brake levers
    levers = {}
    for s in (-1, 1):
        lv_pts = [
            (s * 0.258, 0.122, 0.036),
            (s * 0.295, 0.148, 0.030),
            (s * 0.332, 0.146, 0.026),
            (s * 0.352, 0.132, 0.024),
        ]
        lv = combine("BrakeLever_%s" % ("L" if s < 0 else "R"),
                     [swept_tube(lv_pts, [0.0085, 0.0068, 0.0060, 0.0052], MAT["metal"], segments=12)])
        lv.parent = steer
        levers[s] = lv

    # Sculpted pro MTB armored gloves + articulated curved fingers (zero blocky bricks!)
    arms_parts = []
    for s in (-1, 1):
        gx = s * 0.338
        gy = 0.055
        gz = 0.040
        arms_parts.append(beveled_block((gx, gy - 0.006, gz + 0.015), (0.084, 0.095, 0.038),
                                        MAT["glove"], bevel_w=0.014, segs=3))
        arms_parts.append(beveled_block((gx, gy + 0.032, gz + 0.034), (0.076, 0.026, 0.014),
                                        MAT["carbon"], bevel_w=0.005, segs=3))
        for k in range(3):
            fx = gx + s * (0.004 + k * 0.020)
            arms_parts.append(swept_tube([
                (fx, gy + 0.032, gz + 0.026),
                (fx, gy + 0.054, gz + 0.014),
                (fx, gy + 0.052, gz - 0.014),
                (fx, gy + 0.034, gz - 0.020),
            ], [0.010, 0.0095, 0.0088, 0.0078], MAT["glove"], segments=10))
        idx_x = gx - s * 0.026
        arms_parts.append(swept_tube([
            (idx_x, gy + 0.034, gz + 0.022),
            (s * 0.308, gy + 0.068, gz + 0.010),
            (s * 0.305, gy + 0.092, gz - 0.004),
        ], [0.0095, 0.0085, 0.0075], MAT["glove"], segments=10))
        arms_parts.append(swept_tube([
            (gx - s * 0.038, gy + 0.002, gz + 0.014),
            (gx - s * 0.058, gy + 0.022, gz + 0.004),
            (gx - s * 0.064, gy + 0.030, gz - 0.008),
        ], [0.0125, 0.0105, 0.009], MAT["glove"], segments=10))
        arms_parts.append(tube((gx, gy - 0.050, gz + 0.006), (gx, gy - 0.112, gz - 0.010),
                               0.041, 0.037, MAT["dark"], segments=16))
        arms_parts.append(tube((gx, gy - 0.052, gz + 0.005), (gx, gy - 0.066, gz + 0.002),
                               0.043, 0.042, MAT["orange"], segments=16))
    arms = combine("RiderArms", arms_parts)
    arms.parent = steer
    return steer, levers, arms


def build_fork_and_wheel(steer):
    fork_upper = bpy.data.objects.new("ForkUpper", None)
    fork_upper.empty_display_type = "PLAIN_AXES"
    COL.objects.link(fork_upper)
    fork_upper.parent = steer
    fork_upper.location = (0, 0.0, 0.0)

    parts = []
    # Sculpted CNC-beveled dual-crown DH upper & lower clamps
    parts.append(beveled_block((0, 0.030, -0.025), (0.248, 0.056, 0.028), MAT["carbon"], bevel_w=0.010, segs=3))
    parts.append(beveled_block((0, 0.085, -0.175), (0.248, 0.056, 0.030), MAT["carbon"], bevel_w=0.010, segs=3))
    # Kashima-gold anodized 40mm DH stanchions + machined adjuster dials
    for s in (-1, 1):
        parts.append(tube((s * 0.105, 0.025, 0.010), (s * 0.105, 0.195, -0.390),
                          0.0225, 0.0225, MAT["kashima"], segments=18))
        parts.append(tube((s * 0.105, 0.022, 0.010), (s * 0.105, 0.017, 0.027),
                          0.021, 0.019, MAT["orange"], segments=16))
        parts.append(tube((s * 0.105, 0.017, 0.027), (s * 0.105, 0.015, 0.035),
                          0.013, 0.011, MAT["metal"], segments=12))
    combine("ForkCrown", parts).parent = fork_upper

    lower = bpy.data.objects.new("ForkLower", None)
    lower.empty_display_type = "PLAIN_AXES"
    COL.objects.link(lower)
    lower.parent = fork_upper
    lower.location = (0, 0, 0)

    lower_parts = []
    for s in (-1, 1):
        # Tapered magnesium lower sliders
        lower_parts.append(tube((s * 0.105, 0.185, -0.375), (s * 0.105, 0.305, -0.625),
                                0.034, 0.027, MAT["dark"], segments=18))
        # Dust wiper seal rings
        lower_parts.append(tube((s * 0.105, 0.178, -0.362), (s * 0.105, 0.194, -0.395),
                                0.0365, 0.036, MAT["rubber"], segments=18))
        # Orange factory fork decal wrap
        lower_parts.append(tube((s * 0.105, 0.228, -0.466), (s * 0.105, 0.266, -0.542),
                                0.0318, 0.0295, MAT["orange"], segments=18))
    # Sculpted curved fork arch brace sweeping cleanly over the front tire!
    arch_pts = []
    for i in range(13):
        u = i / 12.0
        ang = math.pi * u  # 0..pi
        ax = -0.105 * math.cos(ang)
        ay = 0.215 + 0.035 * math.sin(ang)
        az = -0.380 + 0.068 * math.sin(ang)
        arch_pts.append((ax, ay, az))
    lower_parts.append(swept_tube(arch_pts, 0.0165, MAT["dark"], segments=14))

    # Boost 20mm thru-axle + quick-release lever
    lower_parts.append(tube((-0.135, 0.305, -0.625), (0.135, 0.305, -0.625), 0.015, 0.015,
                            MAT["metal"], segments=14))
    # Sculpted CNC hydraulic front brake caliper (left side)
    lower_parts.append(beveled_block((-0.086, 0.235, -0.555), (0.042, 0.068, 0.056),
                                     MAT["metal"], bevel_w=0.010, segs=3))

    # Realistic curved tire-hugging DH mudguard + curved orange racing stripe!
    lower_parts.append(curved_fender((0, 0.305, -0.625), 0.408, 60.0, 118.0, 0.066, 0.008, MAT["carbon"]))
    lower_parts.append(curved_fender((0, 0.305, -0.625), 0.413, 63.0, 115.0, 0.013, 0.003, MAT["orange"], steps=14, x_segs=3))
    combine("ForkLowerMesh", lower_parts).parent = lower

    spin = bpy.data.objects.new("WheelSpin", None)
    spin.empty_display_type = "PLAIN_AXES"
    COL.objects.link(spin)
    spin.parent = lower
    spin.location = (0, 0.305, -0.625)

    # High-res 29" DH Front wheel with radially oriented beveled tread lugs, 32 spokes, 203mm vented rotor
    wparts = []
    wparts.append(torus_xz((0, 0, 0), 0.338, 0.047, MAT["rubber"], major_seg=48, minor_seg=14))

    # Radially oriented, chamfered DH tire tread blocks (braking center paddles + angled cornering shoulder knobs!)
    knobs = 40
    for i in range(knobs):
        a = 2.0 * math.pi * i / knobs
        ca, sa = math.cos(a), math.sin(a)
        rot_x = Matrix.Rotation(a, 4, 'X')
        r_center = 0.386
        # Center braking paddle
        wparts.append(beveled_block((0.0, ca * r_center, sa * r_center),
                                    (0.022, 0.014, 0.018), MAT["rubber"],
                                    bevel_w=0.003, segs=1, rot_mat=rot_x))
        # Alternating aggressive shoulder cornering knobs
        side = 0.030 if (i % 2 == 0) else -0.030
        r_side = 0.376
        wparts.append(beveled_block((side, ca * r_side, sa * r_side),
                                    (0.016, 0.016, 0.020), MAT["rubber"],
                                    bevel_w=0.003, segs=1, rot_mat=rot_x))

    # Carbon rim + orange rim stripe + curved sidewall racing decals (vivid wheel spin!)
    wparts.append(torus_xz((0, 0, 0), 0.298, 0.024, MAT["carbon"], major_seg=48, minor_seg=10))
    wparts.append(torus_xz((0, 0, 0), 0.286, 0.009, MAT["orange"], major_seg=40, minor_seg=8))
    for i in range(6):
        a = 2.0 * math.pi * i / 6
        ca, sa = math.cos(a), math.sin(a)
        rot_x = Matrix.Rotation(a, 4, 'X')
        for sx in (-0.045, 0.045):
            wparts.append(beveled_block((sx, ca * 0.336, sa * 0.336),
                                        (0.006, 0.022, 0.056),
                                        MAT["orange"] if i % 2 == 0 else MAT["metal"],
                                        bevel_w=0.0015, segs=1, rot_mat=rot_x))

    # CNC Hub shell with flanges
    wparts.append(tube((-0.058, 0, 0), (0.058, 0, 0), 0.032, 0.032, MAT["metal"], segments=18))
    for sx in (-0.040, 0.040):
        wparts.append(tube((sx - 0.005, 0, 0), (sx + 0.005, 0, 0), 0.044, 0.044, MAT["dark"], segments=18))

    # 32 laced spokes (2-cross tangent lacing!)
    for i in range(32):
        a = 2.0 * math.pi * i / 32
        flange = 0.040 if (i % 2 == 0) else -0.040
        cross_off = 0.22 if ((i // 2) % 2 == 0) else -0.22
        a_rim = a + cross_off
        wparts.append(tube((flange, math.cos(a) * 0.038, math.sin(a) * 0.038),
                           (0, math.cos(a_rim) * 0.292, math.sin(a_rim) * 0.292),
                           0.0028, 0.0020, MAT["metal"], segments=5))

    # 203mm floating brake rotor (left side) with CNC spider carrier
    wparts.append(torus_xz((-0.068, 0, 0), 0.116, 0.015, MAT["metal"], major_seg=36, minor_seg=6))
    for i in range(6):
        a = 2.0 * math.pi * i / 6
        wparts.append(tube((-0.066, math.cos(a) * 0.036, math.sin(a) * 0.036),
                           (-0.068, math.cos(a) * 0.110, math.sin(a) * 0.110),
                           0.010, 0.0075, MAT["orange"], segments=6))

    wheel = combine("FrontWheel", wparts)
    wheel.parent = spin
    return fork_upper, lower, spin


def key_object(obj, action_name, frames, prop, values, index=None):
    if obj.animation_data is None:
        obj.animation_data_create()
    if obj.animation_data.action is not None:
        obj.animation_data.action = None
    obj.animation_data.action = bpy.data.actions.new(action_name)
    for f, v in zip(frames, values):
        if isinstance(v, (tuple, list)):
            setattr(obj, prop, v)
        elif index is None:
            setattr(obj, prop, v)
        else:
            getattr(obj, prop)[index] = v
        obj.keyframe_insert(prop, frame=f)


def build_animations(steer, levers, fork_lower, wheel_spin):
    steer.rotation_mode = "XYZ"
    key_object(steer, "Steer", [0, 30, 60], "rotation_euler",
               [(0, 0, -0.45), (0, 0, 0.0), (0, 0, 0.45)])
    for s, lv in levers.items():
        lv.rotation_mode = "XYZ"
        name = "BrakeL" if s < 0 else "BrakeR"
        key_object(lv, name, [0, 20], "rotation_euler", [(0, 0, 0), (0, 0, -s * 0.28)])
    key_object(fork_lower, "ForkCompress", [0, 20], "location",
               [(0, 0, 0), (0, -0.048, 0.115)])
    # True 360-degree continuous wheel spin (5 quaternion keyframes so glTF never shortcuts!)
    wheel_spin.rotation_mode = "QUATERNION"
    q_frames = [0, 10, 20, 30, 40]
    q_vals = [tuple(Quaternion((1.0, 0.0, 0.0), -0.5 * math.pi * k)) for k in range(5)]
    key_object(wheel_spin, "WheelSpin", q_frames, "rotation_quaternion", q_vals)

    for obj, name in [(steer, "Steer"), (levers[-1], "BrakeL"), (levers[1], "BrakeR"),
                      (fork_lower, "ForkCompress"), (wheel_spin, "WheelSpin")]:
        act = obj.animation_data.action
        track = obj.animation_data.nla_tracks.new()
        track.name = name
        track.strips.new(name, int(act.frame_range[0]), act)
        obj.animation_data.action = None


def main():
    global COL
    bpy.ops.wm.read_factory_settings(use_empty=True)
    COL = get_collection("Bike")
    worldgen.COL = COL
    make_materials()

    root = bpy.data.objects.new("BikeRoot", None)
    root.empty_display_type = "PLAIN_AXES"
    COL.objects.link(root)

    frame = build_frame()
    frame.parent = root
    steer, levers, _arms = build_steer()
    steer.parent = root
    fork_upper, fork_lower, wheel_spin = build_fork_and_wheel(steer)
    build_animations(steer, levers, fork_lower, wheel_spin)

    # High-detail VR subdivision pass (>270k tris across hero bike, >100k on FrontWheel)
    for obj in list(COL.objects):
        if obj.type != "MESH":
            continue
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        # 1x Catmull-Clark for silky organic/curved tubes & tires, 1x Simple to preserve CNC chamfers & tread blocks
        m1 = obj.modifiers.new("SubCC", "SUBSURF")
        m1.subdivision_type = "CATMULL_CLARK"
        m1.levels = 1
        m1.render_levels = 1
        bpy.ops.object.modifier_apply(modifier=m1.name)
        if obj.name in ("FrontWheel", "Frame", "BarAssembly", "ForkLowerMesh", "RiderArms"):
            m2 = obj.modifiers.new("SubFine", "SUBSURF")
            m2.subdivision_type = "CATMULL_CLARK" if obj.name in ("Frame", "RiderArms") else "SIMPLE"
            m2.levels = 1
            m2.render_levels = 1
            bpy.ops.object.modifier_apply(modifier=m2.name)
        obj.select_set(False)

    bpy.context.scene.frame_set(0)
    out = os.path.join(MODELDIR, "bike.glb")
    export_glb(out, list(COL.objects))
    print(f"Exported realistic sculpted bike to {out} ({os.path.getsize(out) / 1024:.1f} KB)")


if __name__ == "__main__":
    main()
