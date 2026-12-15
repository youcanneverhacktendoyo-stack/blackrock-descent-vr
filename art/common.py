"""Shared helpers for Blackrock Descent asset generation (run inside Blender)."""
import os
import math
import random
import numpy as np
import bpy
from mathutils import Vector, Matrix, Euler

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "app", "assets")
TEXDIR = os.path.join(ASSETS, "textures")
DATADIR = os.path.join(ASSETS, "data")
MODELDIR = os.path.join(ASSETS, "models")
for d in (ASSETS, TEXDIR, DATADIR, MODELDIR):
    os.makedirs(d, exist_ok=True)


def srgb_to_linear(c):
    c = np.asarray(c, dtype=np.float64)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(c):
    c = np.asarray(c, dtype=np.float64)
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * (c ** (1 / 2.4)) - 0.055)


def clamp01(x):
    return np.clip(x, 0.0, 1.0)


def smoothstep(t):
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def hash01(ix, iy, seed=0):
    ix = np.asarray(ix, dtype=np.int64)
    iy = np.asarray(iy, dtype=np.int64)
    h = (ix.astype(np.uint64) * np.uint64(374761393) +
         iy.astype(np.uint64) * np.uint64(668265263) +
         np.uint64(seed * 2654435761 + 1013904223)) & np.uint64(0xFFFFFFFF)
    h = (h ^ (h >> np.uint64(13))) * np.uint64(1274126177) & np.uint64(0xFFFFFFFF)
    h = h ^ (h >> np.uint64(16))
    return (h & np.uint64(0xFFFFFFFF)).astype(np.float64) / 4294967295.0


def periodic_noise(w, h, freq, seed=0):
    """Tileable smooth value noise, returns HxW float array in [0,1]."""
    freq = max(1, int(freq))
    gx = np.arange(freq)
    gy = np.arange(freq)
    grid = hash01(gx[None, :], gy[:, None], seed)
    grid = np.concatenate([grid, grid[:, :1]], axis=1)
    grid = np.concatenate([grid, grid[:1, :]], axis=0)
    fx = np.linspace(0, freq, w, endpoint=False)
    fy = np.linspace(0, freq, h, endpoint=False)
    x0 = fx.astype(int)
    y0 = fy.astype(int)
    tx = smoothstep(fx - x0)
    ty = smoothstep(fy - y0)
    a = grid[y0][:, x0]
    b = grid[y0][:, x0 + 1]
    c = grid[y0 + 1][:, x0]
    d = grid[y0 + 1][:, x0 + 1]
    top = a + (b - a) * tx[None, :]
    bot = c + (d - c) * tx[None, :]
    return top + (bot - top) * ty[:, None]


def fbm(w, h, base_freq=4, octaves=5, seed=0, gain=0.5):
    total = np.zeros((h, w), dtype=np.float64)
    amp = 1.0
    norm = 0.0
    for o in range(octaves):
        total += periodic_noise(w, h, base_freq * (2 ** o), seed + o * 17) * amp
        norm += amp
        amp *= gain
    return total / norm


def normal_from_height(height, strength=2.0, wrap=True):
    gy, gx = np.gradient(height)
    if wrap:
        # periodic gradient
        gx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5
        gy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5
    nx = -gx * strength
    ny = -gy * strength
    nz = np.ones_like(nx)
    l = np.sqrt(nx * nx + ny * ny + nz * nz)
    nx /= l
    ny /= l
    nz /= l
    out = np.zeros(height.shape + (4,), dtype=np.float32)
    out[..., 0] = nx * 0.5 + 0.5
    out[..., 1] = ny * 0.5 + 0.5
    out[..., 2] = nz * 0.5 + 0.5
    out[..., 3] = 1.0
    return out


def save_image(name, arr, srgb=True, flip=False):
    """Save float RGBA/RGB numpy array (values 0..1) as a PNG via Blender."""
    if arr.ndim == 2:
        arr = np.stack([arr, arr, arr, np.ones_like(arr)], axis=-1)
    elif arr.shape[2] == 3:
        arr = np.concatenate([arr, np.ones(arr.shape[:2] + (1,), dtype=arr.dtype)], axis=-1)
    arr = np.clip(arr, 0.0, 1.0).astype(np.float32)
    if flip:
        arr = arr[::-1, :, :]
    h, w = arr.shape[:2]
    old = bpy.data.images.get(name)
    if old:
        bpy.data.images.remove(old)
    img = bpy.data.images.new(name, w, h, alpha=True)
    img.pixels.foreach_set(arr.ravel())
    img.filepath_raw = os.path.join(TEXDIR, name + ".png")
    img.file_format = "PNG"
    if not srgb:
        img.colorspace_settings.name = "Non-Color"
    img.save()
    print("TEXTURE", name, w, h)
    return img


def load_image(name, path=None):
    path = path or os.path.join(TEXDIR, name + ".png")
    img = bpy.data.images.load(path, check_existing=True)
    img.name = name
    return img


# ---------------------------------------------------------------------------
# Materials / meshes
# ---------------------------------------------------------------------------

def make_material(name, tex=None, base=(1, 1, 1, 1), roughness=0.85, metallic=0.0,
                  normal_tex=None, alpha_clip=False, double_sided=False,
                  emissive=None, emissive_strength=1.0):
    mat = bpy.data.materials.get(name)
    if mat:
        return mat
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.use_backface_culling = not double_sided
    mat["mtb_double_sided"] = bool(double_sided)
    if alpha_clip:
        mat["mtb_alpha"] = "clip"
    if emissive is not None:
        mat["mtb_emissive"] = True
    nt = mat.node_tree
    nodes, links = nt.nodes, nt.links
    bsdf = nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = base
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    if emissive is not None:
        bsdf.inputs["Emission Color"].default_value = (*emissive, 1.0)
        bsdf.inputs["Emission Strength"].default_value = emissive_strength
    if tex:
        img = load_image(tex)
        node = nodes.new("ShaderNodeTexImage")
        node.image = img
        node.location = (-420, 220)
        node.interpolation = "Linear"
        node.extension = "REPEAT"
        links.new(node.outputs["Color"], bsdf.inputs["Base Color"])
        if alpha_clip:
            links.new(node.outputs["Alpha"], bsdf.inputs["Alpha"])
    if normal_tex:
        img = load_image(normal_tex)
        node = nodes.new("ShaderNodeTexImage")
        node.image = img
        node.location = (-420, -60)
        node.interpolation = "Linear"
        node.extension = "REPEAT"
        nmap = nodes.new("ShaderNodeNormalMap")
        nmap.location = (-180, -60)
        nmap.inputs["Strength"].default_value = 1.0
        links.new(node.outputs["Color"], nmap.inputs["Color"])
        links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def get_collection(name="World"):
    col = bpy.data.collections.get(name)
    if col is None:
        col = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(col)
    return col


def mesh_object(name, verts, faces, uvs=None, colors=None, mat=None,
                smooth=True, collection=None, parent=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], [tuple(f) for f in faces])
    me.update()
    loop_count = sum(len(f) for f in faces)
    def expand_vertex_data(src):
        if src is None:
            return None
        if len(src) == loop_count:
            return src
        if len(src) == len(verts):
            out = []
            for f in faces:
                for vi in f:
                    out.append(src[vi])
            return out
        print("WARN data count mismatch", name, len(src), len(verts), loop_count)
        return None
    uvs = expand_vertex_data(uvs)
    colors = expand_vertex_data(colors)
    if uvs is not None:
        layer = me.uv_layers.new(name="UVMap")
        data = layer.data
        for i, uv in enumerate(uvs):
            if i < len(data):
                data[i].uv = uv
    if colors is not None:
        ca = me.color_attributes.new(name="Col", type="FLOAT_COLOR", domain="CORNER")
        for i, c in enumerate(colors):
            if i < len(ca.data):
                ca.data[i].color = (c[0], c[1], c[2], c[3] if len(c) > 3 else 1.0)
    if mat:
        me.materials.append(mat)
    if smooth:
        for p in me.polygons:
            p.use_smooth = True
    obj = bpy.data.objects.new(name, me)
    (collection or get_collection()).objects.link(obj)
    if parent:
        obj.parent = parent
    return obj


def loop_uvs(verts, faces, scale_u=1.0, scale_v=1.0, offset=(0, 0)):
    """Generate per-loop UVs from vertex positions projected on XZ or XY."""
    uvs = []
    for f in faces:
        for vi in f:
            v = verts[vi]
            uvs.append((v[0] * scale_u + offset[0], v[2] * scale_v + offset[1]))
    return uvs


def add_box(name, center, size, mat, collection=None, parent=None, rot=None):
    cx, cy, cz = center
    sx, sy, sz = size
    verts = [
        (cx - sx / 2, cy - sy / 2, cz - sz / 2), (cx + sx / 2, cy - sy / 2, cz - sz / 2),
        (cx + sx / 2, cy + sy / 2, cz - sz / 2), (cx - sx / 2, cy + sy / 2, cz - sz / 2),
        (cx - sx / 2, cy - sy / 2, cz + sz / 2), (cx + sx / 2, cy - sy / 2, cz + sz / 2),
        (cx + sx / 2, cy + sy / 2, cz + sz / 2), (cx - sx / 2, cy + sy / 2, cz + sz / 2),
    ]
    faces = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    obj = mesh_object(name, verts, faces, loop_uvs(verts, faces, 1.0, 1.0), None, mat,
                      smooth=False, collection=collection, parent=parent)
    if rot:
        obj.rotation_euler = rot
    return obj


def add_cylinder(name, center, radius, depth, mat, segments=12, collection=None,
                 parent=None, rot=None, radius_top=None):
    cx, cy, cz = center
    rt = radius if radius_top is None else radius_top
    verts = []
    for i in range(segments):
        a = 2 * math.pi * i / segments
        verts.append((cx + math.cos(a) * radius, cy + math.sin(a) * radius, cz - depth / 2))
    for i in range(segments):
        a = 2 * math.pi * i / segments
        verts.append((cx + math.cos(a) * rt, cy + math.sin(a) * rt, cz + depth / 2))
    faces = []
    for i in range(segments):
        j = (i + 1) % segments
        faces.append((i, j, segments + j, segments + i))
    faces.append(tuple(range(segments - 1, -1, -1)))
    faces.append(tuple(range(segments, segments * 2)))
    uvs = []
    for f in faces:
        for vi in f:
            v = verts[vi]
            uvs.append((math.atan2(v[1] - cy, v[0] - cx) / (2 * math.pi) + 0.5,
                        (v[2] - cz) / max(depth, 1e-5) + 0.5))
    obj = mesh_object(name, verts, faces, uvs, None, mat, smooth=True,
                      collection=collection, parent=parent)
    if rot:
        obj.rotation_euler = rot
    return obj


def add_cone(name, center, radius, height, mat, segments=10, collection=None,
             parent=None, rot=None):
    cx, cy, cz = center
    verts = [(cx, cy, cz + height)]
    for i in range(segments):
        a = 2 * math.pi * i / segments
        verts.append((cx + math.cos(a) * radius, cy + math.sin(a) * radius, cz))
    faces = []
    for i in range(segments):
        j = (i + 1) % segments
        faces.append((0, 1 + i, 1 + j))
    faces.append(tuple(range(segments, 0, -1)))
    uvs = []
    for f in faces:
        for vi in f:
            v = verts[vi]
            uvs.append((math.atan2(v[1] - cy, v[0] - cx) / (2 * math.pi) + 0.5,
                        (v[2] - cz) / max(height, 1e-5)))
    obj = mesh_object(name, verts, faces, uvs, None, mat, smooth=True,
                      collection=collection, parent=parent)
    if rot:
        obj.rotation_euler = rot
    return obj


def add_quad(name, p0, p1, p2, p3, mat, uv=(0, 0, 1, 1), collection=None, parent=None,
             double_sided=False, color=None):
    verts = [p0, p1, p2, p3]
    faces = [(0, 1, 2, 3)]
    u0, v0, u1, v1 = uv
    uvs = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
    colors = [color] * 4 if color else None
    return mesh_object(name, verts, faces, uvs, colors, mat, smooth=False,
                       collection=collection, parent=parent)


def apply_parent_keep_transform(obj, parent):
    mw = obj.matrix_world.copy()
    obj.parent = parent
    obj.matrix_parent_inverse = parent.matrix_world.inverted()
    obj.matrix_world = mw


def export_glb(path, objects):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objects:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objects[0] if objects else None
    bpy.ops.export_scene.gltf(
        filepath=path,
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_animations=True,
        export_animation_mode="ACTIONS",
        export_force_sampling=True,
        export_frame_step=1,
        export_extras=True,
        export_yup=True,
        export_normals=True,
        export_texcoords=True,
        export_vertex_color="ACTIVE",
        export_materials="EXPORT",
        export_image_format="AUTO",
        export_draco_mesh_compression_enable=False,
        export_skins=True,
        export_all_influences=False,
        export_def_bones=False,
    )
    print("GLB", path, os.path.getsize(path))
