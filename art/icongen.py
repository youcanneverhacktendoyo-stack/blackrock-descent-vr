import math
import os
import random
import bpy
import bmesh
from mathutils import Vector, Euler

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIKE_GLB = os.path.join(ROOT, "app", "assets", "models", "bike.glb")
OUT_PNG = os.path.join(ROOT, "dist", "ic_launcher_512.png")

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene

scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 32
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 4
scene.cycles.diffuse_bounces = 2
scene.cycles.glossy_bounces = 2

scene.render.resolution_x = 512
scene.render.resolution_y = 512
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGBA"
scene.render.filepath = OUT_PNG

try:
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Punchy"
except Exception:
    pass
scene.view_settings.exposure = 0.35

# Dramatic alpine sunset gradient sky
world = bpy.data.worlds.new("IconWorld")
scene.world = world
wn = world.node_tree.nodes
wl = world.node_tree.links
wn.clear()

w_out = wn.new("ShaderNodeOutputWorld")
w_bg = wn.new("ShaderNodeBackground")
w_bg.inputs["Strength"].default_value = 2.0

w_tex = wn.new("ShaderNodeTexCoord")
w_sep = wn.new("ShaderNodeSeparateXYZ")
w_map = wn.new("ShaderNodeMapRange")
w_map.inputs["From Min"].default_value = -0.05
w_map.inputs["From Max"].default_value = 0.42
w_map.inputs["To Min"].default_value = 0.0
w_map.inputs["To Max"].default_value = 1.0

w_ramp = wn.new("ShaderNodeValToRGB")
cr = w_ramp.color_ramp
cr.interpolation = "B_SPLINE"
cr.elements[0].position = 0.0
cr.elements[0].color = (0.98, 0.26, 0.04, 1.0)
cr.elements[1].position = 0.30
cr.elements[1].color = (1.0, 0.56, 0.14, 1.0)
e2 = cr.elements.new(0.62)
e2.color = (0.14, 0.28, 0.52, 1.0)
e3 = cr.elements.new(1.0)
e3.color = (0.02, 0.05, 0.14, 1.0)

wl.new(w_tex.outputs["Generated"], w_sep.inputs["Vector"])
wl.new(w_sep.outputs["Z"], w_map.inputs["Value"])
wl.new(w_map.outputs["Result"], w_ramp.inputs["Fac"])
wl.new(w_ramp.outputs["Color"], w_bg.inputs["Color"])
wl.new(w_bg.outputs["Background"], w_out.inputs["Surface"])

# Import actual downhill MTB
bpy.ops.import_scene.gltf(filepath=BIKE_GLB)
imported = list(bpy.context.scene.objects)
for obj in imported:
    if "RiderArms" in obj.name:
        obj.hide_render = True
        obj.hide_viewport = True

bike_root = bpy.data.objects.new("BikeRoot", None)
scene.collection.objects.link(bike_root)
for obj in imported:
    if obj.parent is None:
        obj.parent = bike_root

bpy.context.view_layer.update()
min_v = Vector((1e9, 1e9, 1e9))
max_v = Vector((-1e9, -1e9, -1e9))
for obj in imported:
    if obj.type == "MESH" and not obj.hide_render:
        for corner in obj.bound_box:
            wc = obj.matrix_world @ Vector(corner)
            min_v.x = min(min_v.x, wc.x)
            min_v.y = min(min_v.y, wc.y)
            min_v.z = min(min_v.z, wc.z)
            max_v.x = max(max_v.x, wc.x)
            max_v.y = max(max_v.y, wc.y)
            max_v.z = max(max_v.z, wc.z)

center = (min_v + max_v) * 0.5
for obj in imported:
    if obj.parent == bike_root:
        obj.location -= center

# Heroic front-3/4 downhill attack angle: hides open rear cutoff, highlights knobby wheel, gold stanchions & handlebars!
bike_root.rotation_euler = Euler((math.radians(8), math.radians(-12), math.radians(-152)), 'XYZ')
bike_root.location = Vector((-0.02, -0.05, -0.06))

def fbm_ridge(x, y, seed=0.0):
    val = 0.0
    amp = 1.0
    freq = 1.0
    for i in range(4):
        s = math.sin(x * freq + seed * (i + 1) * 1.7 + math.cos(y * freq * 0.8 + i))
        c = math.cos(y * freq * 1.1 - seed * (i + 1) * 1.3 + math.sin(x * freq * 0.7))
        ridge = 1.0 - abs(s * 0.6 + c * 0.4)
        val += (ridge * ridge) * amp
        freq *= 2.05
        amp *= 0.48
    return val

# Natural displaced grid alpine mountain range (zero cone striations!)
def make_ridge_range(name, y_pos, width, depth, height, z_base, col, snow=True, seed=1.0):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_grid(bm, x_segments=64, y_segments=28, size=1.0)
    for v in bm.verts:
        nx = v.co.x  # -1..1
        ny = v.co.y  # -1..1
        # Twin peaks flanking the center sun valley
        valley = 0.42 + 0.58 * (1.0 - math.exp(-((nx + 0.08) * 2.1) ** 2))
        env_y = max(0.0, 1.0 - (ny * ny))
        h = fbm_ridge(nx * 2.6, ny * 2.2, seed=seed) * valley * env_y
        v.co.x = nx * width * 0.5
        v.co.y = y_pos + ny * depth * 0.5
        v.co.z = z_base + h * height
    bm.to_mesh(mesh)
    bm.free()
    for poly in mesh.polygons:
        poly.use_smooth = True

    obj = bpy.data.objects.new(name, mesh)
    scene.collection.objects.link(obj)

    mat = bpy.data.materials.new(name + "_Mat")
    nt = mat.node_tree
    nodes = nt.nodes
    links = nt.links
    bsdf = nodes.get("Principled BSDF")
    bsdf.inputs["Roughness"].default_value = 0.90

    if snow:
        tex = nodes.new("ShaderNodeTexCoord")
        sep = nodes.new("ShaderNodeSeparateXYZ")
        ramp = nodes.new("ShaderNodeValToRGB")
        ramp.color_ramp.elements[0].position = 0.52
        ramp.color_ramp.elements[0].color = (*col, 1.0)
        ramp.color_ramp.elements[1].position = 0.80
        ramp.color_ramp.elements[1].color = (0.86, 0.88, 0.94, 1.0)
        links.new(tex.outputs["Generated"], sep.inputs["Vector"])
        links.new(sep.outputs["Z"], ramp.inputs["Fac"])
        links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
    else:
        bsdf.inputs["Base Color"].default_value = (*col, 1.0)

    obj.data.materials.append(mat)
    return obj

# Far snow-capped alpine range with dramatic V-valley around the glowing sun
make_ridge_range("FarAlps", y_pos=14.0, width=22.0, depth=7.0, height=4.6, z_base=-2.6, col=(0.06, 0.08, 0.14), snow=True, seed=3.7)
# Mid dark blackrock ridge
make_ridge_range("MidBlackrock", y_pos=7.5, width=14.0, depth=4.0, height=2.2, z_base=-2.2, col=(0.04, 0.045, 0.06), snow=False, seed=8.2)
# Foreground rocky crest sweeping beneath the front tire
make_ridge_range("ForeCrest", y_pos=1.2, width=7.0, depth=2.6, height=0.85, z_base=-1.35, col=(0.055, 0.045, 0.038), snow=False, seed=15.4)

# Glowing golden sunset sun disc framed cleanly in the alpine V-valley
bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24, radius=2.1, location=(-0.35, 18.0, 1.65))
sun_disc = bpy.context.active_object
sun_mat = bpy.data.materials.new("SunDiscMat")
sn = sun_mat.node_tree.nodes
sl = sun_mat.node_tree.links
sn.clear()
s_out = sn.new("ShaderNodeOutputMaterial")
s_em = sn.new("ShaderNodeEmission")
s_em.inputs["Color"].default_value = (1.0, 0.60, 0.14, 1.0)
s_em.inputs["Strength"].default_value = 6.0
sl.new(s_em.outputs["Emission"], s_out.inputs["Surface"])
sun_disc.data.materials.append(sun_mat)

# Lighting: Dramatic warm key + blazing sunset rim + cool alpine shadow fill
def add_light(name, ltype, loc, rot_deg, energy, color, size=1.0):
    ld = bpy.data.lights.new(name, type=ltype)
    ld.energy = energy
    ld.color = color
    if ltype == "AREA":
        ld.size = size
    lo = bpy.data.objects.new(name, ld)
    scene.collection.objects.link(lo)
    lo.location = loc
    lo.rotation_euler = Euler(tuple(math.radians(a) for a in rot_deg), 'XYZ')
    return lo

add_light("KeyLight", "AREA", (-1.6, -2.4, 1.7), (58, 0, -32), 260, (1.0, 0.90, 0.78), size=1.5)
add_light("SunsetRim", "AREA", (-0.6, 2.2, 1.4), (72, 0, 195), 680, (1.0, 0.48, 0.10), size=1.6)
add_light("CoolFill", "AREA", (2.2, -1.6, -0.2), (96, 0, 52), 160, (0.38, 0.64, 1.0), size=2.0)

cam_data = bpy.data.cameras.new("IconCam")
cam_data.lens = 50
cam_obj = bpy.data.objects.new("IconCam", cam_data)
scene.collection.objects.link(cam_obj)
cam_obj.location = Vector((0.02, -1.95, -0.02))
direction = Vector((0.02, 0.0, 0.02)) - cam_obj.location
cam_obj.rotation_euler = direction.to_track_quat('-Z', 'Y').to_euler()
scene.camera = cam_obj

bpy.ops.render.render(write_still=True)
print("Rendered icon:", OUT_PNG)
