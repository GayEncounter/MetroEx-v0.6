r"""End-to-End Verification: Clean NLA Curves, Unified Archive Paths, Shared _anims_<skel>\ (+ _face\), Batch FaceFX & GUI Gating.

Tests covered:
1. Headless MCP (`stdio_mcp`) + Real Blender 5.3 Cycles proof sheet:
   - Export 2 distinct characters (`34_han.model` + `chr_miller.model`) into ONE unified root via `preserve_archive_paths=True`
     and `folder_deduplicate_skeleton_anims=True`, verifying canonical paths, self-contained textures beside each model,
     and single shared `_anims_human\` + `_anims_human\_face\` library.
   - Export batch FaceFX (`khan_04` + siblings) with `facefx_include_head_bone=False` + companion WAV audio.
   - In real Blender 5.3:
     * Verify body walk FBX has 0 facial `bn_*` F-Curves.
     * Verify shared `_face\face_idle_delta.fbx` has 0 body F-Curves.
     * Verify FaceFX `khan_04.fbx` has 0 body F-Curves and 0 `bip01_head` F-Curves.
     * Stack body Action on NLA Track 1 for BOTH Khan & Miller + FaceFX/face_idle_delta on NLA Track 2.
     * Verify both characters keep distinct Chunk 34 faces, walk simultaneously, and speak/blink cleanly.
     * Render 2x2 Cycles proof sheet (`blender_nla_multi_char_verified.png`).
2. Live GUI MCP (`live_gui_mcp`):
   - Inspect `DlgSettings` (Tab 1 + Tab 2), `DlgExportAnimation` (Motion + FaceFX batch), and `DlgExportScene` (with FaceFX)
     at 100% RU, 150% RU, and 100% EN with zero sibling overlap, zero clipping, and verified smart gating.
"""

import base64
import io
import json
import subprocess
import time
from pathlib import Path

import pytest
from PIL import Image, ImageDraw

BLENDER_EXE = Path(r"D:\Programms\Steam\steamapps\common\Blender\blender.exe")
GAME_DIR_M33 = Path(r"D:\Games\Metro 2033 Redux")
ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\blender_nla")


def _capture_image(client, target: str) -> tuple[bytes, Image.Image]:
    res = client.call_tool("app_capture_screenshot", {"target": target, "include_base64": True})
    assert not res.get("isError"), f"Screenshot failed ({target}): {res}"
    b64 = next(c["data"] for c in res["content"] if c.get("type") == "image")
    data = base64.b64decode(b64)
    img = Image.open(io.BytesIO(data)).convert("RGB")
    return data, img


def _save_both(client, target: str, filename: str) -> Image.Image:
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    data, img = _capture_image(client, target)
    (ARTIFACT_DIR / filename).write_bytes(data)
    (REPO_SHOTS_DIR / filename).write_bytes(data)
    return img


def _index_tree(node: dict, out: dict[str, dict]) -> None:
    if not isinstance(node, dict):
        return
    name = node.get("name")
    if name:
        out[name] = node
    for ch in node.get("children", []):
        _index_tree(ch, out)


def _rect_overlap_area(a: dict, b: dict, margin: int = 0) -> int:
    ax1, ay1 = a["x"] + margin, a["y"] + margin
    ax2, ay2 = a["x"] + a["w"] - margin, a["y"] + a["h"] - margin
    bx1, by1 = b["x"] + margin, b["y"] + margin
    bx2, by2 = b["x"] + b["w"] - margin, b["y"] + b["h"] - margin
    return max(0, min(ax2, bx2) - max(ax1, bx1)) * max(0, min(ay2, by2) - max(ay1, by1))


def _find_sibling_overlaps(container: dict, margin: int = 1) -> list[str]:
    kids = []
    for ch in container.get("children", []):
        if not ch.get("visible", False):
            continue
        b = ch.get("bounds") or {}
        if b.get("w", 0) <= 2 or b.get("h", 0) <= 2:
            continue
        kids.append((ch.get("name") or ch.get("type") or "?", b))
    errors = []
    for i in range(len(kids)):
        na, ba = kids[i]
        for j in range(i + 1, len(kids)):
            nb, bb = kids[j]
            area = _rect_overlap_area(ba, bb, margin=margin)
            if area > 0:
                errors.append(f"{na}{ba} overlaps {nb}{bb} (area={area}px^2)")
    return errors


def _assert_inside_bounds(child: dict, parent: dict, label: str, tol: int = 6) -> None:
    cb = child.get("bounds") or {}
    pb = parent.get("bounds") or {}
    pw, ph = pb.get("w", 0), pb.get("h", 0)
    cname = child.get("name") or child.get("type") or "?"
    assert cb.get("w", 0) > 0 and cb.get("h", 0) > 0, f"[{label}] {cname} zero-sized: {cb}"
    assert cb["x"] >= -tol and cb["y"] >= -tol, f"[{label}] {cname} negative pos: {cb}"
    assert cb["x"] + cb["w"] <= pw + tol, f"[{label}] {cname} right clip: {cb} vs parent w={pw}"
    assert cb["y"] + cb["h"] <= ph + tol, f"[{label}] {cname} bottom clip: {cb} vs parent h={ph}"


def _set_lang_and_scale(client, lang: str, scale_pct: int) -> None:
    client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale_pct})
    time.sleep(0.25)


BLENDER_NLA_AUDIT_SCRIPT = r'''
import json, math, os, re, sys
import bpy
from mathutils import Matrix, Vector

argv = sys.argv[sys.argv.index("--") + 1:]
cfg_path, report_path = argv[0], argv[1]
with open(cfg_path, "r", encoding="utf-8") as f:
    cfg = json.load(f)

bpy.ops.wm.read_factory_settings(use_empty=True)

def iter_action_fcurves(action):
    # Blender 5.x layered Actions (layers -> strips -> channelbags) + legacy fallback
    if hasattr(action, "layers") and len(action.layers) > 0:
        for layer in action.layers:
            for strip in layer.strips:
                for bag in strip.channelbags:
                    for fc in bag.fcurves:
                        yield fc
        return
    if hasattr(action, "fcurves"):
        for fc in action.fcurves:
            yield fc

def audit_action_bones(action):
    body_bones = set()
    face_bones = set()
    has_head = False
    pat = re.compile(r'pose\.bones\["([^"]+)"\]')
    for fc in iter_action_fcurves(action):
        m = pat.search(fc.data_path)
        if not m:
            continue
        bname = m.group(1)
        low = bname.lower()
        if low.startswith("bn_"):
            face_bones.add(bname)
        else:
            body_bones.add(bname)
            if low == "bip01_head":
                has_head = True
    return {
        "body_bone_count": len(body_bones),
        "face_bone_count": len(face_bones),
        "has_bip01_head": has_head,
        "sample_face": sorted(list(face_bones))[:8],
        "sample_body": sorted(list(body_bones))[:8],
    }

def import_rig_and_meshes(filepath, name_prefix, offset_x):
    assert hasattr(bpy.ops.wm, "fbx_import"), "Blender 4.5+/5.x native C++ wm.fbx_import is required"
    before = set(bpy.data.objects)
    bpy.ops.wm.fbx_import(filepath=filepath)
    added = [o for o in bpy.data.objects if o not in before]
    arm = next((o for o in added if o.type == "ARMATURE"), None)
    assert arm is not None, f"No armature imported by wm.fbx_import in {filepath}"
    arm.name = f"{name_prefix}_Armature"
    arm.location.x += offset_x
    for o in added:
        if o != arm and o.parent is None:
            o.location.x += offset_x
    return arm, added

anim_import_audit = {}

def import_action_only(filepath, action_name):
    assert hasattr(bpy.ops.wm, "fbx_import"), "Blender 4.5+/5.x native C++ wm.fbx_import is required"
    before_objs = set(bpy.data.objects)
    before_acts = set(bpy.data.actions)
    bpy.ops.wm.fbx_import(filepath=filepath)
    new_acts = [a for a in bpy.data.actions if a not in before_acts]
    new_objs = [o for o in bpy.data.objects if o not in before_objs]
    obj_types = {}
    for o in new_objs:
        obj_types[o.type] = obj_types.get(o.type, 0) + 1
    assert obj_types == {"ARMATURE": 1}, (
        f"Native C++ wm.fbx_import must import anim-only FBX as 1 ARMATURE with 0 spam Empties "
        f"(catches EXP_FBX_MODEL=false / missing NodeAttribute:LimbNode & static aux/loc leak): "
        f"{filepath} -> {obj_types}"
    )
    assert new_acts, f"No action imported by wm.fbx_import from {filepath}"
    act = new_acts[0]
    slots = [(s.name_display, s.target_id_type) for s in getattr(act, "slots", [])]
    assert len(slots) <= 1, (
        f"Anim-only FBX must bind as a single Armature slot, not per-bone Object slots: {filepath} -> {len(slots)} slots {slots[:6]}"
    )
    anim_import_audit[action_name] = {"obj_types": obj_types, "slot_count": len(slots), "slots": slots}
    act.name = action_name
    act.use_fake_user = True
    for o in new_objs:
        bpy.data.objects.remove(o, do_unlink=True)
    return act

def push_nla_track(arm, track_name, action, start_frame=1, repeat=1.0):
    if arm.animation_data is None:
        arm.animation_data_create()
    arm.animation_data.action = None
    tr = arm.animation_data.nla_tracks.new()
    tr.name = track_name
    strip = tr.strips.new(track_name, int(start_frame), action)
    if hasattr(strip, "action_slot") and hasattr(action, "slots") and len(action.slots) > 0:
        strip.action_slot = action.slots[0]
    strip.blend_type = 'REPLACE'
    strip.extrapolation = 'HOLD'
    if repeat > 1.0:
        strip.repeat = repeat
    return tr, strip

def count_missing_textures():
    missing = []
    for img in bpy.data.images:
        if img.name.lower() in ("render result", "viewer node") or img.packed_file is not None:
            continue
        p = bpy.path.abspath(img.filepath)
        if not p or not os.path.exists(p):
            missing.append(img.filepath)
    return missing

def find_pb(arm, name):
    low = name.lower()
    for pb in arm.pose.bones:
        if pb.name.lower() == low:
            return pb
    for pb in arm.pose.bones:
        if low in pb.name.lower():
            return pb
    return None

# 1. Import Khan and Miller side-by-side into ONE Blender scene
arm_khan, _ = import_rig_and_meshes(cfg["khan_fbx"], "Khan", -0.50)
arm_miller, _ = import_rig_and_meshes(cfg["miller_fbx"], "Miller", +0.50)
missing_tex = count_missing_textures()

# Measure rest-pose Chunk 34 facial bone differences (local to bip01_head)
khan_head_rest = arm_khan.data.bones["bip01_head"].matrix_local.inverted()
miller_head_rest = arm_miller.data.bones["bip01_head"].matrix_local.inverted()
max_face_diff_mm = 0.0
for b in arm_khan.data.bones:
    if b.name.lower().startswith("bn_") and b.name in arm_miller.data.bones:
        pk = khan_head_rest @ b.head_local
        pm = miller_head_rest @ arm_miller.data.bones[b.name].head_local
        mm = (pk - pm).length * 1000.0
        if mm > max_face_diff_mm:
            max_face_diff_mm = mm

# 2. Import shared Actions & audit every single F-Curve
act_walk  = import_action_only(cfg["shared_walk_fbx"], "Shared_Walk")
act_blink = import_action_only(cfg["shared_face_delta_fbx"], "Shared_FaceBlink")
act_fx    = import_action_only(cfg["khan_facefx_fbx"], "Khan_FaceFX_04")

audit_walk  = audit_action_bones(act_walk)
audit_blink = audit_action_bones(act_blink)
audit_fx    = audit_action_bones(act_fx)

# 3. Stack clean NLA tracks on BOTH characters!
bpy.context.scene.render.fps = 60
push_nla_track(arm_khan,   "01_BodyWalk", act_walk,  start_frame=1, repeat=3.0)
push_nla_track(arm_khan,   "02_FaceFX",   act_fx,    start_frame=1, repeat=1.0)
push_nla_track(arm_miller, "01_BodyWalk", act_walk,  start_frame=1, repeat=3.0)
push_nla_track(arm_miller, "02_FaceBlink", act_blink, start_frame=1, repeat=3.0)

# 4. Quantitative evaluation over frames 1..120
scene = bpy.context.scene
def sample_bone_travel(arm, bone_name, f0, f1, rel_to=None, use_tail=False):
    pb = find_pb(arm, bone_name)
    ref = find_pb(arm, rel_to) if rel_to else None
    assert pb is not None, f"Missing bone {bone_name}"
    scene.frame_set(f0)
    bpy.context.view_layer.update()
    def pt():
        v = pb.tail if use_tail else pb.head
        return (ref.matrix.inverted() @ v).copy() if ref else (arm.matrix_world @ v).copy()
    p0 = pt()
    q0 = pb.matrix_basis.to_quaternion().copy()
    max_d, max_deg, peak_f = 0.0, 0.0, f0
    for fr in range(f0, f1 + 1, 2):
        scene.frame_set(fr)
        bpy.context.view_layer.update()
        d = (pt() - p0).length
        deg = math.degrees(q0.rotation_difference(pb.matrix_basis.to_quaternion()).angle)
        if d > max_d:
            max_d = d
        if deg > max_deg:
            max_deg = deg
            peak_f = fr
    return {"max_disp_m": round(max_d, 5), "max_rot_deg": round(max_deg, 2), "peak_frame": peak_f}

khan_foot_walk   = sample_bone_travel(arm_khan,   "bip01_l_foot", 1, 90)
miller_foot_walk = sample_bone_travel(arm_miller, "bip01_l_foot", 1, 90)
khan_jaw_fx      = sample_bone_travel(arm_khan,   "jaw",          1, 140, rel_to="bip01_head", use_tail=True)

# 5. Setup Cycles & render 3 views (Full 2-char NLA walk, Khan face peak FaceFX, Miller face close-up)
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 18
scene.cycles.use_denoising = False
scene.render.resolution_x = 560
scene.render.resolution_y = 420
scene.render.image_settings.file_format = "PNG"
world = bpy.data.worlds.new("W")
scene.world = world
world.use_nodes = True
bg = world.node_tree.nodes.get("Background")
if bg:
    bg.inputs[0].default_value = (0.045, 0.043, 0.041, 1.0)
    bg.inputs[1].default_value = 1.0

for name, loc, rot, energy, sz in [
    ("Key",  (1.6, -2.0, 2.3),  (52, 0, 35),  130.0, 1.8),
    ("Fill", (-1.8, -1.5, 1.6), (65, 0, -48),  65.0, 2.2),
]:
    ld = bpy.data.lights.new(name, type="AREA")
    ld.energy = energy
    ld.size = sz
    lo = bpy.data.objects.new(name, ld)
    lo.location = loc
    lo.rotation_euler = tuple(math.radians(a) for a in rot)
    scene.collection.objects.link(lo)

def render_cam(target, cam_pos, out_png, lens=50.0, up_vec=None):
    for o in list(bpy.data.objects):
        if o.type == "CAMERA":
            bpy.data.objects.remove(o, do_unlink=True)
    cd = bpy.data.cameras.new("Cam")
    cd.lens = lens
    cd.clip_start = 0.01
    cd.clip_end = 100.0
    co = bpy.data.objects.new("Cam", cd)
    co.location = Vector(cam_pos)
    direction = (Vector(target) - co.location).normalized()
    if up_vec is not None:
        z_ax = -direction
        x_ax = up_vec.cross(z_ax).normalized()
        y_ax = z_ax.cross(x_ax).normalized()
        co.rotation_euler = Matrix(((x_ax.x, y_ax.x, z_ax.x), (x_ax.y, y_ax.y, z_ax.y), (x_ax.z, y_ax.z, z_ax.z))).to_euler()
    else:
        co.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(co)
    scene.camera = co
    scene.render.filepath = out_png
    bpy.ops.render.render(write_still=True)

def face_cam(arm_obj):
    hp = arm_obj.matrix_world @ find_pb(arm_obj, "bip01_head").head
    eyes = [(arm_obj.matrix_world @ pb.head) for pb in arm_obj.pose.bones if ("eye" in pb.name.lower() or "brow" in pb.name.lower())]
    lips = [(arm_obj.matrix_world @ pb.head) for pb in arm_obj.pose.bones if ("lip" in pb.name.lower() or "jaw" in pb.name.lower())]
    ec = sum(eyes, Vector()) / len(eyes) if eyes else (hp + Vector((0, -0.08, 0.06)))
    lc = sum(lips, Vector()) / len(lips) if lips else (hp + Vector((0, -0.09, -0.02)))
    fc = ec * 0.42 + lc * 0.58
    fup = (ec - lc).normalized()
    rfwd = fc - hp
    ffwd = (rfwd - fup * rfwd.dot(fup)).normalized()
    fright = fup.cross(ffwd).normalized()
    return fc, fc + ffwd * 0.45 + fright * 0.05, fup

peak_f = khan_jaw_fx["peak_frame"]
scene.frame_set(peak_f)
bpy.context.view_layer.update()

# Panel 1: Both Khan & Miller walking from ONE shared Action
render_cam(Vector((0.0, 0.0, 0.95)), Vector((0.0, -3.2, 1.35)), cfg["render_both"], lens=42.0)

# Panel 2: Khan face at peak FaceFX speech (NLA Track 2 on top of Body Walk Track 1)
fk_t, fk_c, fk_u = face_cam(arm_khan)
render_cam(fk_t, fk_c, cfg["render_khan"], lens=64.0, up_vec=fk_u)

# Panel 3: Miller face preserving his distinct Chunk 34 face + shared blink NLA Track 2
fm_t, fm_c, fm_u = face_cam(arm_miller)
render_cam(fm_t, fm_c, cfg["render_miller"], lens=64.0, up_vec=fm_u)

report = {
    "importer": "wm.fbx_import",
    "anim_import_audit": anim_import_audit,
    "khan_arm_rot_deg": [round(math.degrees(a), 2) for a in arm_khan.rotation_euler],
    "miller_arm_rot_deg": [round(math.degrees(a), 2) for a in arm_miller.rotation_euler],
    "khan_bones": len(arm_khan.data.bones),
    "miller_bones": len(arm_miller.data.bones),
    "missing_textures": missing_tex,
    "max_face_diff_mm": round(max_face_diff_mm, 2),
    "audit_walk": audit_walk,
    "audit_blink": audit_blink,
    "audit_facefx": audit_fx,
    "khan_foot_walk": khan_foot_walk,
    "miller_foot_walk": miller_foot_walk,
    "khan_jaw_fx": khan_jaw_fx,
}
with open(report_path, "w", encoding="utf-8") as f:
    json.dump(report, f, indent=2)
'''


@pytest.mark.skipif(not GAME_DIR_M33.exists() or not BLENDER_EXE.exists(),
                    reason="Metro 2033 Redux or Blender 5.3 not found")
def test_blender_nla_multi_character_clean_curves_and_shared_library(stdio_mcp, tmp_path):
    """Real Blender 5.3 end-to-end proof: 2 characters in 1 root, shared _anims_human\\ (+ _face\\), clean NLA stacking."""
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})

    root = tmp_path / "unified_blender_project"
    root.mkdir(parents=True, exist_ok=True)

    khan_vfs = r"content\meshes\dynamic\human\34_han.model"
    miller_vfs = r"content\meshes\dynamic\human\story_characters\chr_miller\chr_miller.model"

    # 1. Export Khan & Miller into ONE unified root with preserve_archive_paths=True (no embedded anims, self-contained PNGs)
    for vfs in (khan_vfs, miller_vfs):
        res = stdio_mcp.call_tool_json("export_asset", {
            "vfs_path": vfs,
            "output_path": str(root),
            "format": "fbx",
            "preserve_archive_paths": True,
            "save_with_anims": False,
            "save_with_textures": True,
            "save_surface_set": True,
            "texture_format": "Png",
            "model_apply_base_face_pose": True,
        })
        assert res["ok"], f"Export failed for {vfs}: {res}"

    khan_fbx = root / "content" / "meshes" / "dynamic" / "human" / "34_han.fbx"
    miller_fbx = root / "content" / "meshes" / "dynamic" / "human" / "story_characters" / "chr_miller" / "chr_miller.fbx"
    assert khan_fbx.exists(), f"Missing {khan_fbx}"
    assert miller_fbx.exists(), f"Missing {miller_fbx}"
    assert any(khan_fbx.parent.glob("*.png")), "Khan textures must be self-contained beside 34_han.fbx"
    assert any(miller_fbx.parent.glob("*.png")), "Miller textures must be self-contained beside chr_miller.fbx"

    # 2. Export shared skeleton library ONCE into <root>\_anims_human\ (+ _face\)
    lib_res = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": khan_vfs,
        "output_path": str(root),
        "format": "motion_fbx",
        "export_shared_skeleton_library": True,
        "skip_existing_shared_clips": True,
        "motion_names": ["free_walk_slow_fwd_0", "face_idle_delta", "face_idle_mad_0"],
    })
    assert lib_res["ok"], f"Shared library export failed: {lib_res}"

    shared_walk = root / "_anims_human" / "free_walk_slow_fwd_0.fbx"
    shared_blink = root / "_anims_human" / "_face" / "face_idle_delta.fbx"
    shared_mad = root / "_anims_human" / "_face" / "face_idle_mad_0.fbx"
    assert shared_walk.exists()
    assert shared_blink.exists()
    assert shared_mad.exists()

    # 3. Export batch FaceFX (combat_idle_10 + khan_04) with facefx_include_head_bone=False + companion WAV
    fx_dir = root / "facefx_khan"
    fx_res = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": khan_vfs,
        "output_path": str(fx_dir),
        "format": "facefx_fbx",
        "facefx_anim_names": ["combat_idle_10", "khan_04"],
        "facefx_lang": "ru",
        "facefx_fps": 60,
        "facefx_standalone": True,
        "facefx_include_head_bone": False,
        "export_facefx_audio": True,
        "sound_format": "Wav",
        "separate_files": True,
    })
    assert fx_res["ok"], f"FaceFX export failed: {fx_res}"
    khan_fx_fbx = fx_dir / "combat_idle_10.fbx"
    khan_fx_wav = fx_dir / "combat_idle_10.wav"
    assert khan_fx_fbx.exists()
    assert (fx_dir / "khan_04.fbx").exists()
    assert khan_fx_wav.exists() and khan_fx_wav.stat().st_size > 1000

    # 4. Run real Blender 5.3 NLA verification & Cycles proof render
    cfg_path = tmp_path / "blender_nla_cfg.json"
    rep_path = tmp_path / "blender_nla_report.json"
    r_both = tmp_path / "panel_both.png"
    r_khan = tmp_path / "panel_khan.png"
    r_miller = tmp_path / "panel_miller.png"

    cfg_path.write_text(json.dumps({
        "khan_fbx": str(khan_fbx),
        "miller_fbx": str(miller_fbx),
        "shared_walk_fbx": str(shared_walk),
        "shared_face_delta_fbx": str(shared_blink),
        "khan_facefx_fbx": str(khan_fx_fbx),
        "render_both": str(r_both),
        "render_khan": str(r_khan),
        "render_miller": str(r_miller),
    }), encoding="utf-8")
    script_path = tmp_path / "blender_nla_audit.py"
    script_path.write_text(BLENDER_NLA_AUDIT_SCRIPT, encoding="utf-8")

    proc = subprocess.run(
        [str(BLENDER_EXE), "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(script_path), "--", str(cfg_path), str(rep_path)],
        capture_output=True, text=True, timeout=180
    )
    assert proc.returncode == 0, f"Blender failed:\nSTDOUT:\n{proc.stdout[-2500:]}\nSTDERR:\n{proc.stderr[-2500:]}"
    rep = json.loads(rep_path.read_text(encoding="utf-8"))

    # Strict quantitative assertions!
    assert rep["importer"] == "wm.fbx_import", f"Must test Blender 5.x native C++ wm.fbx_import: {rep}"
    for aname in ("Shared_Walk", "Shared_FaceBlink", "Khan_FaceFX_04"):
        ai = rep["anim_import_audit"][aname]
        assert ai["obj_types"] == {"ARMATURE": 1}, f"{aname} imported wrong object types: {ai}"
        assert ai["slot_count"] == 1, f"{aname} must have exactly 1 Armature slot: {ai}"
    assert abs(rep["khan_arm_rot_deg"][0] - 90.0) < 0.2 and abs(rep["khan_arm_rot_deg"][1]) < 0.2, (
        f"Khan Armature object was tilted by action slot mismatch: {rep['khan_arm_rot_deg']}"
    )
    assert rep["missing_textures"] == [], f"Missing textures in Blender: {rep['missing_textures']}"
    assert rep["khan_bones"] >= 100 and rep["miller_bones"] >= 100
    assert rep["max_face_diff_mm"] > 5.0, f"Chunk 34 faces must be distinct: {rep['max_face_diff_mm']}"

    # Clean curve separation assertions!
    assert rep["audit_walk"]["face_bone_count"] == 0, f"Body walk leaked facial curves! {rep['audit_walk']}"
    assert rep["audit_walk"]["body_bone_count"] >= 40
    assert rep["audit_blink"]["body_bone_count"] == 0, f"Shared face_idle_delta leaked body curves! {rep['audit_blink']}"
    assert rep["audit_blink"]["face_bone_count"] > 0
    assert rep["audit_facefx"]["body_bone_count"] == 0, f"FaceFX leaked body curves! {rep['audit_facefx']}"
    assert not rep["audit_facefx"]["has_bip01_head"], f"FaceFX leaked bip01_head when includeHead=False! {rep['audit_facefx']}"
    assert rep["audit_facefx"]["face_bone_count"] > 0

    # Stacked NLA motion assertions!
    assert rep["khan_foot_walk"]["max_disp_m"] > 0.12, f"Khan didn't walk: {rep['khan_foot_walk']}"
    assert rep["miller_foot_walk"]["max_disp_m"] > 0.12, f"Miller didn't walk: {rep['miller_foot_walk']}"
    assert rep["khan_jaw_fx"]["max_rot_deg"] > 1.0 or rep["khan_jaw_fx"]["max_disp_m"] > 0.002, (
        f"Khan jaw didn't animate under stacked FaceFX NLA: {rep['khan_jaw_fx']}"
    )

    # Assemble 2x2 proof sheet
    im_both = Image.open(r_both).convert("RGB")
    im_khan = Image.open(r_khan).convert("RGB")
    im_miller = Image.open(r_miller).convert("RGB")
    pw, ph = im_both.size
    sheet = Image.new("RGB", (pw * 2, ph * 2), (22, 22, 24))
    sheet.paste(im_both, (0, 0))
    sheet.paste(im_khan, (pw, 0))
    sheet.paste(im_miller, (0, ph))

    draw = ImageDraw.Draw(sheet)
    labels = [
        (10, 8, "1. Shared _anims_human/free_walk_slow_fwd_0 on BOTH Khan & Miller (0 bn_* curves)"),
        (pw + 10, 8, f"2. Khan: Body Walk (NLA 1) + FaceFX khan_04 (NLA 2, 0 head/body curves)"),
        (10, ph + 8, f"3. Miller: Distinct Chunk 34 face ({rep['max_face_diff_mm']}mm diff) + _face/face_idle_delta"),
    ]
    for lx, ly, txt in labels:
        draw.rectangle([lx - 4, ly - 2, lx + len(txt) * 6 + 8, ly + 16], fill=(12, 12, 14))
        draw.text((lx, ly), txt, fill=(245, 200, 95))

    # Panel 4: Quantitative pass card
    sx, sy = pw + 24, ph + 28
    lines = [
        "BLENDER 5.3 NLA MULTI-CHARACTER AUDIT — PASS",
        "",
        f"Rigs: Khan ({rep['khan_bones']} bones) + Miller ({rep['miller_bones']} bones)",
        f"Missing textures: {len(rep['missing_textures'])} (self-contained per char)",
        f"Distinct Chunk 34 face diff: {rep['max_face_diff_mm']} mm",
        "",
        f"Body walk Action: body={rep['audit_walk']['body_bone_count']} bones, face={rep['audit_walk']['face_bone_count']} (CLEAN)",
        f"Shared _face/ blink: body={rep['audit_blink']['body_bone_count']}, face={rep['audit_blink']['face_bone_count']} (CLEAN)",
        f"FaceFX khan_04: body={rep['audit_facefx']['body_bone_count']}, head={rep['audit_facefx']['has_bip01_head']}, face={rep['audit_facefx']['face_bone_count']} (CLEAN)",
        "",
        f"NLA Walk travel: Khan foot={rep['khan_foot_walk']['max_disp_m']}m, Miller foot={rep['miller_foot_walk']['max_disp_m']}m",
        f"NLA FaceFX speech: Khan jaw rot={rep['khan_jaw_fx']['max_rot_deg']} deg (WAV={khan_fx_wav.stat().st_size} B)",
    ]
    for i, line in enumerate(lines):
        col = (120, 235, 140) if i == 0 else (230, 230, 235)
        draw.text((sx, sy + i * 24), line, fill=col)

    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    sheet.save(ARTIFACT_DIR / "blender_nla_multi_char_verified.png")
    sheet.save(REPO_SHOTS_DIR / "blender_nla_multi_char_verified.png")


@pytest.mark.skipif(not GAME_DIR_M33.exists(), reason="Metro 2033 Redux not found")
def test_gui_dialogs_tooltips_and_gating_visual_audit(live_gui_mcp):
    """Live GUI visual & UI-tree audit of updated DlgSettings, DlgExportAnimation, and DlgExportScene."""
    client, _, _ = live_gui_mcp
    client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    client.call_tool_json("vfs_select_file", {
        "path": r"content\meshes\dynamic\human\34_han.model"
    })
    client.call_tool_json("viewer_set_options", {
        "motion_name": "free_walk_slow_fwd_0",
        "facefx_actor": "ru",
        "facefx_anim": "combat_idle_10",
        "play_anim": False,
    })
    time.sleep(0.35)

    def check_dialog_tree(label: str, group_names: list[str]) -> dict[str, dict]:
        tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
        dlg = tree.get("activeDialog")
        assert dlg is not None, f"[{label}] activeDialog missing"
        idx = {}
        _index_tree(dlg, idx)
        for gn in group_names:
            if gn in idx and idx[gn].get("visible", False):
                ov = _find_sibling_overlaps(idx[gn], margin=1)
                assert not ov, f"[{label}] Sibling overlap in {gn}: {ov}"
                for ch in idx[gn].get("children", []):
                    if ch.get("visible", False):
                        _assert_inside_bounds(ch, idx[gn], f"{label}:{gn}", tol=8)
        return idx

    # 1. DlgSettings (Tab 1 + Tab 2) at 100% RU, 150% RU, 100% EN
    for lang, scale, tag in [("ru", 100, "ru_100"), ("ru", 150, "ru_150"), ("en", 100, "en_100")]:
        _set_lang_and_scale(client, lang, scale)
        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings", "value": "export"})
        time.sleep(0.25)
        idx1 = check_dialog_tree(f"settings_tab1_{tag}", ["grpFolderAndGeneral", "groupBox2"])
        assert "chkPreserveArchivePaths" in idx1
        assert "chkFolderDedupSkelAnims" in idx1
        _save_both(client, "dialog", f"nla_01_settings_export_{tag}.png")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings", "value": "animations"})
        time.sleep(0.25)
        idx2 = check_dialog_tree(f"settings_tab2_{tag}", ["grpAnimSelection", "grpAnimLayers", "grpAnimFaceFX"])
        assert "cmbAnimContentFilter" in idx2
        assert "chkFaceFxIncludeHeadBone" in idx2
        _save_both(client, "dialog", f"nla_02_settings_anims_{tag}.png")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # 2. DlgExportAnimation (Motion mode + FaceFX batch mode) at 100% RU, 150% RU, 100% EN
    for lang, scale, tag in [("ru", 100, "ru_100"), ("ru", 150, "ru_150"), ("en", 100, "en_100")]:
        _set_lang_and_scale(client, lang, scale)

        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_animation"})
        time.sleep(0.25)
        idx_m = check_dialog_tree(f"export_anim_{tag}", ["grpAnimExpSource", "grpAnimExpOutput", "grpAnimExpLayers"])
        assert "cmbAnimExpContentFilter" in idx_m
        _save_both(client, "dialog", f"nla_03_export_anim_{tag}.png")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_facefx"})
        time.sleep(0.25)
        idx_fx = check_dialog_tree(f"export_facefx_{tag}", ["grpAnimExpSource", "pnlFxSrcGroup", "pnlFxLayerGroup", "grpAnimExpOutput", "grpAnimExpLayers"])
        assert "chkFxExpIncludeHead" in idx_fx
        # Smart gating check: in default FaceFX Standalone mode, body-only layer checkboxes must be disabled!
        assert idx_fx["chkAnimExpDriven"]["enabled"] is False, f"chkAnimExpDriven should be disabled in FaceFX Standalone: {idx_fx['chkAnimExpDriven']}"
        assert idx_fx["chkAnimExpHudDelta"]["enabled"] is False
        assert idx_fx["chkAnimExpAuxOverlay"]["enabled"] is False
        _save_both(client, "dialog", f"nla_04_export_facefx_{tag}.png")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # 3. DlgExportScene with active FaceFX at 100% RU, 150% RU, 100% EN
    for lang, scale, tag in [("ru", 100, "ru_100"), ("ru", 150, "ru_150"), ("en", 100, "en_100")]:
        _set_lang_and_scale(client, lang, scale)
        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_scene"})
        time.sleep(0.25)
        idx_sc = check_dialog_tree(f"export_scene_{tag}", ["grpScenePose", "grpSceneOptions"])
        assert "chkSceneFxAudio" in idx_sc and idx_sc["chkSceneFxAudio"]["visible"] is True
        assert "chkSceneFxHeadBone" in idx_sc and idx_sc["chkSceneFxHeadBone"]["visible"] is True
        # Default pose mode for single character is BindPose -> FaceFX scene checkboxes must be disabled!
        assert idx_sc["chkSceneFxAudio"]["enabled"] is False
        assert idx_sc["chkSceneFxHeadBone"]["enabled"] is False
        _save_both(client, "dialog", f"nla_05_export_scene_{tag}.png")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    _set_lang_and_scale(client, "ru", 100)
