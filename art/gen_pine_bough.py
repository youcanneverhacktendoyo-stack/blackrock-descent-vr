"""Build a real 3D Douglas-fir pine bough in Blender bmesh and render a 1024x1024 RGBA alpha-cutout sprite."""
import math
import os
import random
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "app", "assets", "textures", "needles.png")

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 16
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 2
scene.render.resolution_x = 1024
scene.render.resolution_y = 1024
scene.render.film_transparent = True
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGBA"
scene.render.filepath = OUT

# Materials: woody brown twig + 3 natural alpine spruce/fir needle shades
def make_mat(name, col, rough=0.72):
    m = bpy.data.materials.new(name)
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*col, 1.0)
    bsdf.inputs["Roughness"].default_value = rough
    return m

mat_twig = make_mat("Twig", (0.14, 0.085, 0.048), 0.88)
mat_needles = [
    make_mat("NeedleDark", (0.042, 0.095, 0.032), 0.68),
    make_mat("NeedleMid",  (0.068, 0.145, 0.045), 0.62),
    make_mat("NeedleSun",  (0.110, 0.215, 0.062), 0.56),
]

rng = random.Random(77)
bm_twig = bmesh.new()
bm_n = [bmesh.new(), bmesh.new(), bmesh.new()]


def add_cylinder(bm, p0, p1, r0, r1, segs=6):
    p0, p1 = Vector(p0), Vector(p1)
    d = p1 - p0
    L = d.length
    if L < 1e-5:
        return
    q = Vector((0, 0, 1)).rotation_difference(d.normalized())
    m = Matrix.Translation((p0 + p1) * 0.5) @ q.to_matrix().to_4x4()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs,
                          radius1=r0, radius2=r1, depth=L, matrix=m)


def add_needle(bm, base, direction, length, width):
    d = direction.normalized()
    side = d.cross(Vector((0, 0, 1)))
    if side.length < 1e-4:
        side = Vector((1, 0, 0))
    else:
        side.normalize()
    v0 = bm.verts.new(base - side * (width * 0.5))
    v1 = bm.verts.new(base + side * (width * 0.5))
    v2 = bm.verts.new(base + d * (length * 0.65) + side * (width * 0.35))
    v3 = bm.verts.new(base + d * length)
    v4 = bm.verts.new(base + d * (length * 0.65) - side * (width * 0.35))
    bm.faces.new((v0, v1, v2, v3, v4))


def populate_shoot(p0, p1, r0, r1, n_needles, n_len):
    p0, p1 = Vector(p0), Vector(p1)
    add_cylinder(bm_twig, p0, p1, r0, r1, segs=6)
    d = (p1 - p0)
    ang = math.atan2(d.y, d.x)
    for i in range(n_needles):
        u = i / max(1, n_needles - 1)
        pos = p0.lerp(p1, u)
        taper = 0.55 + 0.45 * math.sin(min(1.0, u * 1.05) * math.pi * 0.85)
        for side in (-1, 1):
            na = ang + side * rng.uniform(0.42, 1.08) + rng.uniform(-0.10, 0.10)
            nz = rng.uniform(-0.28, 0.38)
            ndir = Vector((math.cos(na), math.sin(na), nz))
            nl = n_len * taper * rng.uniform(0.76, 1.24)
            nw = 0.011 * rng.uniform(0.85, 1.2)
            # Pick dark/mid/sun needle shade based on z height & randomness
            bi = 2 if (nz > 0.15 and rng.random() > 0.35) else (0 if nz < -0.05 else 1)
            add_needle(bm_n[bi], pos + Vector((0, 0, rng.uniform(-0.008, 0.008))), ndir, nl, nw)


# Main bough axis from y = -0.92 to y = +0.92 in XY plane
populate_shoot((0, -0.92, 0), (0, 0.90, 0), 0.022, 0.006, 95, 0.15)

# Lush natural lateral sub-branches
subs = [
    (-0.74, -0.82, 0.62, 58, 0.145),
    (-0.68,  0.80, 0.64, 58, 0.145),
    (-0.46, -0.74, 0.72, 66, 0.155),
    (-0.40,  0.72, 0.70, 66, 0.155),
    (-0.14, -0.66, 0.64, 58, 0.145),
    (-0.08,  0.64, 0.62, 58, 0.145),
    ( 0.18, -0.58, 0.50, 48, 0.135),
    ( 0.24,  0.56, 0.48, 48, 0.135),
    ( 0.48, -0.50, 0.36, 36, 0.125),
    ( 0.54,  0.48, 0.34, 36, 0.125),
    ( 0.70, -0.40, 0.22, 24, 0.110),
    ( 0.74,  0.38, 0.20, 24, 0.110),
]

for sy, ang_off, blen, ncnt, nlen in subs:
    sx = rng.uniform(-0.015, 0.015)
    a = math.pi * 0.5 + ang_off + rng.uniform(-0.05, 0.05)
    p0 = Vector((sx, sy, rng.uniform(-0.01, 0.01)))
    p1 = p0 + Vector((math.cos(a) * blen, math.sin(a) * blen, rng.uniform(-0.02, 0.02)))
    populate_shoot(p0, p1, 0.012, 0.004, ncnt, nlen)
    if blen > 0.45:
        for su, da in ((0.42, 0.46), (0.68, -0.42)):
            m0 = p0.lerp(p1, su)
            a2 = a + (da if ang_off < 0 else -da)
            m1 = m0 + Vector((math.cos(a2) * blen * 0.42, math.sin(a2) * blen * 0.42, rng.uniform(-0.01, 0.01)))
            populate_shoot(m0, m1, 0.007, 0.003, 28, nlen * 0.85)


def finish_mesh(bm, name, mat):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    obj = bpy.data.objects.new(name, me)
    scene.collection.objects.link(obj)
    obj.data.materials.append(mat)


finish_mesh(bm_twig, "TwigMesh", mat_twig)
for idx, bm in enumerate(bm_n):
    finish_mesh(bm, f"Needles_{idx}", mat_needles[idx])

# Bright alpine sun + soft sky fill
world = bpy.data.worlds.new("W")
scene.world = world
bg = world.node_tree.nodes.get("Background")
bg.inputs["Color"].default_value = (0.35, 0.44, 0.52, 1.0)
bg.inputs["Strength"].default_value = 0.8

ld = bpy.data.lights.new("Sun", type="SUN")
ld.energy = 4.2
ld.color = (1.0, 0.96, 0.88)
lo = bpy.data.objects.new("Sun", ld)
scene.collection.objects.link(lo)
lo.rotation_euler = Euler((math.radians(28), math.radians(-20), 0), 'XYZ')

# Orthographic top-down camera framing the full bough cleanly
cam_d = bpy.data.cameras.new("Cam")
cam_d.type = "ORTHO"
cam_d.ortho_scale = 2.02
cam_o = bpy.data.objects.new("Cam", cam_d)
scene.collection.objects.link(cam_o)
cam_o.location = (0, 0, 2.5)
cam_o.rotation_euler = (0, 0, 0)
scene.camera = cam_o

bpy.ops.render.render(write_still=True)
print("Rendered 3D Cycles pine bough sprite:", OUT, flush=True)
