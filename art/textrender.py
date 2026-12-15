"""Text, logo, and banner textures rendered in Blender (Cycles) for the game."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy
import math
from common import TEXDIR

FONT_DIR = "/System/Library/Fonts/Supplemental"
FONT_MONO = "/Applications/Blender.app/Contents/Resources/5.3/datafiles/fonts/DejaVuSansMono.woff2"
FONT_DIN = os.path.join(FONT_DIR, "DIN Condensed Bold.ttf")
FONT_IMPACT = os.path.join(FONT_DIR, "Impact.ttf")
FONT_CJK = "/System/Library/Fonts/STHeiti Medium.ttc"


def _check_fonts():
    for p in (FONT_MONO, FONT_DIN, FONT_IMPACT, FONT_CJK):
        print("FONT", p, os.path.exists(p))


def _emission_mat(name, color, strength=1.5):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Color"].default_value = (*color, 1)
    em.inputs["Strength"].default_value = strength
    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
    return mat


def _make_scene(w, h):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = 8
    sc.cycles.max_bounces = 1
    sc.cycles.transparent_max_bounces = 8
    sc.cycles.use_denoising = False
    sc.render.resolution_x = w
    sc.render.resolution_y = h
    sc.render.resolution_percentage = 100
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.color_depth = "8"
    sc.view_settings.view_transform = "Standard"
    sc.view_settings.look = "None"
    sc.view_settings.exposure = 0
    sc.view_settings.gamma = 1
    # orthographic camera, world height = 2
    cam_data = bpy.data.cameras.new("cam")
    cam_data.type = "ORTHO"
    cam_data.ortho_scale = 2.0 * w / h
    cam = bpy.data.objects.new("cam", cam_data)
    sc.collection.objects.link(cam)
    cam.location = (0, 0, 10)
    cam.rotation_euler = (0, 0, 0)
    sc.camera = cam
    return sc


def _text(sc, body, font_path, size, pos, color, name, align="CENTER", spacing=1.0):
    cu = bpy.data.curves.new(name, type="FONT")
    cu.body = body
    cu.size = size
    cu.align_x = align
    cu.align_y = "CENTER"
    cu.space_character = spacing
    if font_path and os.path.exists(font_path):
        try:
            cu.font = bpy.data.fonts.load(font_path, check_existing=True)
        except Exception as e:
            print("FONT_FAIL", font_path, e)
    cu.offset = 0.006
    ob = bpy.data.objects.new(name, cu)
    ob.location = (pos[0], pos[1], 0)
    sc.collection.objects.link(ob)
    mat = _emission_mat("mat_" + name, color)
    ob.data.materials.append(mat)
    return ob


def _render(sc, name):
    sc.render.filepath = os.path.join(TEXDIR, name + ".png")
    bpy.ops.render.render(write_still=True)
    print("TEXTRENDER", name, os.path.getsize(sc.render.filepath))


def render_font_atlas():
    w, h = 2048, 768
    cols, rows = 16, 6
    cell_w = w / cols
    cell_h = h / rows
    sc = _make_scene(w, h)
    # world height = 2, 6 rows -> row height 1/3; cell 1/3 world units
    for idx in range(96):
        ch = chr(32 + idx)
        col = idx % cols
        row = idx // cols
        x = (col + 0.5) / cols * (2.0 * w / h) - (w / h)
        y = 1.0 - (row + 0.5) / rows * 2.0
        if ch == " ":
            continue
        _text(sc, ch, FONT_MONO, 0.285, (x, y), (1, 1, 1), "g%02d" % idx, spacing=1.0)
    _render(sc, "font_atlas")


def render_logo():
    w, h = 2048, 1024
    sc = _make_scene(w, h)
    # world: width 4, height 2
    _text(sc, "BLACKROCK", FONT_DIN, 0.78, (0, 0.38), (0.96, 0.96, 0.96), "logo1", spacing=0.92)
    _text(sc, "DESCENT", FONT_DIN, 1.05, (0, -0.28), (0.95, 0.36, 0.06), "logo2", spacing=0.92)
    _text(sc, "VR DOWNHILL  /  TIME ATTACK", FONT_MONO, 0.145, (0, -0.84), (0.75, 0.78, 0.8), "logo3")
    _render(sc, "logo")


def render_banners():
    w, h = 2048, 512
    sc = _make_scene(w, h)
    _text(sc, "BLACKROCK DESCENT", FONT_DIN, 0.95, (0, 0.24), (0.96, 0.96, 0.96), "b1", spacing=0.9)
    _text(sc, "PICO MOUNTAIN BIKE WORLD SERIES", FONT_MONO, 0.135, (0, -0.50), (0.95, 0.45, 0.10), "b2")
    _render(sc, "banner_start")

    sc = _make_scene(w, h)
    _text(sc, "FINISH", FONT_DIN, 1.2, (0, 0.0), (0.95, 0.4, 0.06), "f1", spacing=0.95)
    _render(sc, "banner_finish")

    for i in range(1, 5):
        sc = _make_scene(1024, 256)
        _text(sc, "CHECKPOINT %d" % i, FONT_DIN, 0.55, (0, 0.06), (0.95, 0.55, 0.12), "cp%d" % i)
        _text(sc, "SPLIT", FONT_MONO, 0.12, (0, -0.48), (0.8, 0.85, 0.9), "cps%d" % i)
        _render(sc, "banner_cp%d" % i)

    signs = [("sign_jump", "JUMP"), ("sign_rocks", "ROCK GARDEN"),
             ("sign_wall", "WALLRIDE"), ("sign_drop", "DROP"), ("sign_start", "START")]
    for name, body in signs:
        sc = _make_scene(512, 256)
        _text(sc, body, FONT_DIN, 0.42, (0, 0.0), (0.95, 0.45, 0.08), "s_" + name)
        _render(sc, name)


def render_help():
    w, h = 2048, 1024
    sc = _make_scene(w, h)
    _text(sc, "如何骑行", FONT_CJK, 0.34, (0, 0.65), (0.95, 0.45, 0.10), "h0")
    _text(sc, "左摇杆：转向     扳机：刹车", FONT_CJK, 0.19, (0, 0.28), (0.92, 0.92, 0.92), "h1")
    _text(sc, "A 键：跳跃        B 键：回到检查点", FONT_CJK, 0.19, (0, 0.04), (0.92, 0.92, 0.92), "h2")
    _text(sc, "低头看车把上的码表，保持速度冲过终点", FONT_CJK, 0.17, (0, -0.24), (0.75, 0.8, 0.85), "h3")
    _text(sc, "戴好头显，抓紧车把，出发！", FONT_CJK, 0.17, (0, -0.46), (0.75, 0.8, 0.85), "h4")
    _render(sc, "help_zh")


def main():
    _check_fonts()
    render_font_atlas()
    render_logo()
    render_banners()
    render_help()
    print("TEXTRENDER_DONE")


if __name__ == "__main__":
    main()
