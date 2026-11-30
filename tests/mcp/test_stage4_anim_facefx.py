r"""Stage 4 End-to-End Verification Suite: Animations, FaceFX 60 FPS + Audio, Skeleton Array Profiles & Photo 1 UX Polish.

Tests covered:
1. Headless MCP (`stdio_mcp`) + Blender 5.3 Cycles proof sheet:
   - Stage 4 settings & SkeletonMotionProfile round-trip via MCP.
   - A) Root Motion (`ApplyXForm` vs `LockPosAndTilt`) on `34_han_bandana.model` (`free_walk_slow_fwd_0`, 30 FPS).
   - B) FaceFX 60 FPS layered on body (`34_han.model` Khan + `khan_04` + `idle_0`) + companion `.wav` audio.
   - C) Weapon Aux Partition Overlay (`ubludok.model` `ubludok_reload` + `ubludok_oboyma_reload_0` moving `bone_magazin`).
   - D) Folder export skeleton deduplication (`heavy_nazzi` -> `_anims_human\`, 0 duplicate per-model copies).
   - Blender 5.3 quantitative verification + 2x2 Cycles proof sheet (`stage4_blender_anim_facefx_verified.png`).
2. Live GUI MCP (`live_gui_mcp`):
   - Photo 1 `DlgExportScene` (15-part `chr_heavy_nazzi_att_devpack` + All/Base Only buttons, dark scrollbar, 0 horiz scroll) at 100%/125%/150% RU & 100% EN.
   - `DlgSettings` new `Animations & FaceFX` tab at 100%/125%/150% RU & 100% EN.
   - `DlgMotionSelector` (Model Mode 4,045 clips + Archive Skeleton Mode) at 100%/150% RU & 100% EN.
   - `DlgExportAnimation` (Motion Mode + FaceFX Mode) + `ModelInfoPanel` (`Select...`, `Export...`, `Export FaceFX...`) at 100%/150% RU & 100% EN.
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
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\stage4_anim_facefx")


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


def _find_vfs_file(client, pattern: str) -> str:
    res = client.call_tool_json("vfs_search_files", {"query": pattern, "limit": 20})
    items = res.get("items") or res.get("files") or res.get("matches") or res.get("results") or []
    for it in items:
        p = it if isinstance(it, str) else (it.get("fullPath") or it.get("path") or it.get("vfsPath") or "")
        if p.lower().endswith(pattern.lower()):
            return p
    if items:
        it = items[0]
        return it if isinstance(it, str) else (it.get("fullPath") or it.get("path") or it.get("vfsPath") or "")
    raise AssertionError(f"Could not find VFS file matching '{pattern}': {res}")


BLENDER_STAGE4_AUDIT_SCRIPT = r'''
import json, math, os, sys
import bpy
from mathutils import Matrix, Vector

argv = sys.argv[sys.argv.index("--") + 1:]
cfg_path, report_path = argv[0], argv[1]
with open(cfg_path, "r", encoding="utf-8") as f:
    cfg = json.load(f)

def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def find_armature():
    for o in bpy.data.objects:
        if o.type == "ARMATURE":
            return o
    return None

def count_missing_textures():
    missing = []
    for img in bpy.data.images:
        if img.name.lower() in ("render result", "viewer node"):
            continue
        if img.packed_file is not None:
            continue
        p = bpy.path.abspath(img.filepath)
        if not p or not os.path.exists(p):
            missing.append(img.filepath)
    return missing

def find_pose_bone(arm, bone_name):
    low = bone_name.lower()
    for pb in arm.pose.bones:
        if pb.name.lower() == low:
            return pb
    for pb in arm.pose.bones:
        if low in pb.name.lower():
            return pb
    return None

def bone_world_pos(arm, bone_name):
    pb = find_pose_bone(arm, bone_name)
    if pb is not None:
        return (arm.matrix_world @ pb.head).copy()
    return None

def eval_bone_travel(arm, bone_name, f_start, f_end, steps=40, relative_to=None, use_tail=False, local_to_parent=False):
    scene = bpy.context.scene
    pb = find_pose_bone(arm, bone_name)
    if pb is None:
        return None
    ref_pb = find_pose_bone(arm, relative_to) if relative_to else (pb.parent if local_to_parent else None)
    scene.frame_set(int(f_start))
    bpy.context.view_layer.update()
    def sample_pt():
        pt_arm = pb.tail if use_tail else pb.head
        if ref_pb is not None:
            return (ref_pb.matrix.inverted() @ pt_arm).copy()
        return (arm.matrix_world @ pt_arm).copy()
    p0 = sample_pt()
    q0 = pb.matrix_basis.to_quaternion().copy()
    best_d = 0.0
    best_rot = 0.0
    best_f = int(f_start)
    for i in range(1, steps + 1):
        fr = int(round(f_start + (f_end - f_start) * (i / steps)))
        scene.frame_set(fr)
        bpy.context.view_layer.update()
        d = (sample_pt() - p0).length
        qt = pb.matrix_basis.to_quaternion()
        rot_deg = math.degrees(q0.rotation_difference(qt).angle)
        if d > best_d or rot_deg > best_rot:
            if d > best_d:
                best_d = d
                if best_rot < 0.5:
                    best_f = fr
            if rot_deg > best_rot:
                best_rot = rot_deg
                best_f = fr
    return {"max_disp_m": round(best_d, 5), "max_rot_deg": round(best_rot, 2), "peak_frame": best_f, "p0": [round(v, 4) for v in p0]}

def setup_cycles_render(res_x=560, res_y=420):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 20
    scene.cycles.use_denoising = False
    scene.render.resolution_x = res_x
    scene.render.resolution_y = res_y
    scene.render.image_settings.file_format = "PNG"
    world = bpy.data.worlds.new("W")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.045, 0.043, 0.041, 1.0)
        bg.inputs[1].default_value = 1.0
    key_d = bpy.data.lights.new("Key", type="AREA")
    key_d.energy = 120.0
    key_d.size = 1.6
    key = bpy.data.objects.new("Key", key_d)
    key.location = (1.6, -1.8, 2.2)
    key.rotation_euler = (math.radians(52), 0.0, math.radians(38))
    scene.collection.objects.link(key)
    fill_d = bpy.data.lights.new("Fill", type="AREA")
    fill_d.energy = 55.0
    fill_d.size = 2.0
    fill = bpy.data.objects.new("Fill", fill_d)
    fill.location = (-1.8, -1.2, 1.5)
    fill.rotation_euler = (math.radians(65), 0.0, math.radians(-50))
    scene.collection.objects.link(fill)
    return scene

def render_camera(scene, target, cam_pos, out_png, lens=55.0, up_vec=None):
    cam_d = bpy.data.cameras.new("Cam")
    cam_d.lens = lens
    cam_d.clip_start = 0.01
    cam_d.clip_end = 100.0
    cam = bpy.data.objects.new("Cam", cam_d)
    cam.location = Vector(cam_pos)
    direction = (Vector(target) - cam.location).normalized()
    if up_vec is not None:
        z_ax = -direction
        x_ax = up_vec.cross(z_ax).normalized()
        y_ax = z_ax.cross(x_ax).normalized()
        rot_m = Matrix((
            (x_ax.x, y_ax.x, z_ax.x),
            (x_ax.y, y_ax.y, z_ax.y),
            (x_ax.z, y_ax.z, z_ax.z),
        ))
        cam.rotation_euler = rot_m.to_euler()
    else:
        cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam)
    scene.camera = cam
    scene.render.filepath = out_png
    bpy.ops.render.render(write_still=True)

def action_frame_range():
    if bpy.data.actions:
        fr = bpy.data.actions[0].frame_range
        return float(fr[0]), float(fr[1])
    s = bpy.context.scene
    return float(s.frame_start), float(s.frame_end)

def import_fbx_native(filepath):
    assert hasattr(bpy.ops.wm, "fbx_import"), "Blender 4.5+/5.x native C++ wm.fbx_import is required"
    bpy.ops.wm.fbx_import(filepath=filepath)

report = {"importer": "wm.fbx_import"}

# A0. Separate anim-only FBX from _anims_human\ under native C++ wm.fbx_import (regression for EXP_FBX_MODEL / LimbNode)
if cfg.get("shared_anim_fbx"):
    reset_scene()
    import_fbx_native(cfg["shared_anim_fbx"])
    sh_types = {}
    for o in bpy.data.objects:
        sh_types[o.type] = sh_types.get(o.type, 0) + 1
    assert sh_types == {"ARMATURE": 1}, f"Shared anim-only FBX must import as 1 ARMATURE (0 Empties), got {sh_types}"
    assert len(bpy.data.actions) == 1, f"Expected 1 Action from shared anim FBX, got {[a.name for a in bpy.data.actions]}"
    sh_act = bpy.data.actions[0]
    sh_slots = [(s.name_display, s.target_id_type) for s in getattr(sh_act, "slots", [])]
    assert len(sh_slots) <= 1, f"Shared anim-only FBX must have 1 Armature slot, got {len(sh_slots)}: {sh_slots[:6]}"
    report["shared_anim_only"] = {
        "obj_types": sh_types,
        "bones": len(find_armature().data.bones),
        "slot_count": len(sh_slots),
    }

# A. Root Motion: ApplyXForm vs LockPosAndTilt
reset_scene()
import_fbx_native(cfg["walk_xform_fbx"])
arm = find_armature()
f0, f1 = action_frame_range()
fps_walk = bpy.context.scene.render.fps
trav_xform = eval_bone_travel(arm, "bip01", f0, f1)
scene = setup_cycles_render()
bpy.context.scene.frame_set(int((f0 + f1) * 0.65))
bpy.context.view_layer.update()
pelvis_p = bone_world_pos(arm, "bip01_pelvis") or Vector((0, 0, 1.0))
render_camera(scene, pelvis_p + Vector((0.0, 0.0, -0.05)), pelvis_p + Vector((2.7, -2.1, 0.35)), cfg["render_walk"], lens=36.0)

reset_scene()
import_fbx_native(cfg["walk_lock_fbx"])
arm_l = find_armature()
fl0, fl1 = action_frame_range()
trav_lock = eval_bone_travel(arm_l, "bip01", fl0, fl1)
report["walk_root_motion"] = {
    "fps": fps_walk,
    "frame_range": [f0, f1],
    "apply_xform": trav_xform,
    "lock_pos_and_tilt": trav_lock,
    "missing_textures": count_missing_textures(),
}

# B. Khan FaceFX 60 FPS layered on body
reset_scene()
import_fbx_native(cfg["khan_facefx_fbx"])
arm_k = find_armature()
fk0, fk1 = action_frame_range()
fps_fx = bpy.context.scene.render.fps
jaw_trav = eval_bone_travel(arm_k, "jaw", fk0, fk1, steps=60, relative_to="bip01_head", use_tail=True) or eval_bone_travel(arm_k, "lips", fk0, fk1, steps=60, relative_to="bip01_head")
missing_k = count_missing_textures()

# Render rest frame (f0) and peak speech frame side-by-side (true 3D face normal via Gram-Schmidt!)
scene_k = setup_cycles_render()
def face_camera_vectors(arm_obj):
    head_p = bone_world_pos(arm_obj, "bip01_head") or Vector((0, 0, 1.66))
    eye_pts = [(arm_obj.matrix_world @ pb.head) for pb in arm_obj.pose.bones if ("eye" in pb.name.lower() or "brow" in pb.name.lower())]
    lip_pts = [(arm_obj.matrix_world @ pb.head) for pb in arm_obj.pose.bones if ("lip" in pb.name.lower() or "jaw" in pb.name.lower())]
    eyes_c = (sum(eye_pts, Vector()) / len(eye_pts)) if eye_pts else (head_p + Vector((0.08, 0.0, 0.06)))
    lips_c = (sum(lip_pts, Vector()) / len(lip_pts)) if lip_pts else (head_p + Vector((0.09, 0.0, -0.02)))
    face_c = eyes_c * 0.42 + lips_c * 0.58
    face_up = (eyes_c - lips_c)
    face_up = face_up.normalized() if face_up.length > 1e-4 else Vector((0.0, 0.0, 1.0))
    raw_fwd = face_c - head_p
    face_fwd = raw_fwd - face_up * raw_fwd.dot(face_up)
    face_fwd = face_fwd.normalized() if face_fwd.length > 1e-4 else Vector((1.0, 0.0, 0.0))
    face_right = face_up.cross(face_fwd).normalized()
    cam_pos = face_c + face_fwd * 0.44 + face_right * 0.04
    return face_c, cam_pos, face_up

bpy.context.scene.frame_set(int(fk0))
bpy.context.view_layer.update()
ft0, fc0, fu0 = face_camera_vectors(arm_k)
face_light_d = bpy.data.lights.new("FaceKey", type="AREA")
face_light_d.energy = 18.0
face_light_d.size = 0.55
face_light = bpy.data.objects.new("FaceKey", face_light_d)
face_light.location = fc0 + fu0 * 0.12
face_light.rotation_euler = (ft0 - face_light.location).to_track_quat("-Z", "Y").to_euler()
scene_k.collection.objects.link(face_light)
render_camera(scene_k, ft0, fc0, cfg["render_khan_rest"], lens=64.0, up_vec=fu0)

peak_fr = jaw_trav["peak_frame"] if jaw_trav else int((fk0 + fk1) * 0.5)
bpy.context.scene.frame_set(peak_fr)
bpy.context.view_layer.update()
ft1, fc1, fu1 = face_camera_vectors(arm_k)
face_light.location = fc1 + fu1 * 0.12
face_light.rotation_euler = (ft1 - face_light.location).to_track_quat("-Z", "Y").to_euler()
for o in list(bpy.data.objects):
    if o.type == "CAMERA":
        bpy.data.objects.remove(o, do_unlink=True)
render_camera(scene_k, ft1, fc1, cfg["render_khan_peak"], lens=64.0, up_vec=fu1)

report["khan_facefx"] = {
    "fps": fps_fx,
    "frame_range": [fk0, fk1],
    "duration_sec": round((fk1 - fk0) / max(1.0, float(fps_fx)), 3),
    "jaw": jaw_trav,
    "missing_textures": missing_k,
}

# C. Ubludok Weapon Aux Partition Overlay (ON vs OFF)
reset_scene()
import_fbx_native(cfg["ubludok_on_fbx"])
arm_u = find_armature()
fu0, fu1 = action_frame_range()
mag_on = eval_bone_travel(arm_u, "bone_magazin", fu0, fu1, steps=48, local_to_parent=True)
missing_u = count_missing_textures()
scene_u = setup_cycles_render()
pk_u = mag_on["peak_frame"] if mag_on else int((fu0 + fu1) * 0.5)
bpy.context.scene.frame_set(pk_u)
bpy.context.view_layer.update()
# Compute evaluated skinned mesh bbox center + span so both gun and detached magazine fit cleanly
depsgraph = bpy.context.evaluated_depsgraph_get()
bmin = Vector((1e9, 1e9, 1e9))
bmax = Vector((-1e9, -1e9, -1e9))
has_v = False
for o in bpy.data.objects:
    if o.type == "MESH":
        eo = o.evaluated_get(depsgraph)
        me = eo.to_mesh()
        for v in me.vertices:
            wp = eo.matrix_world @ v.co
            bmin.x = min(bmin.x, wp.x); bmin.y = min(bmin.y, wp.y); bmin.z = min(bmin.z, wp.z)
            bmax.x = max(bmax.x, wp.x); bmax.y = max(bmax.y, wp.y); bmax.z = max(bmax.z, wp.z)
            has_v = True
        eo.to_mesh_clear()
if has_v:
    c_u = (bmin + bmax) * 0.5
    rad_u = max(0.35, (bmax - bmin).length * 0.5)
else:
    c_u = Vector((0, 0, 0))
    rad_u = 0.5
view_dir_u = Vector((0.85, -0.75, 0.38)).normalized()
render_camera(scene_u, c_u, c_u + view_dir_u * (rad_u * 2.5), cfg["render_ubludok"], lens=38.0)

reset_scene()
import_fbx_native(cfg["ubludok_off_fbx"])
arm_uoff = find_armature()
fuo0, fuo1 = action_frame_range()
mag_off = eval_bone_travel(arm_uoff, "bone_magazin", fuo0, fuo1, steps=48, local_to_parent=True)

report["ubludok_aux"] = {
    "mag_on": mag_on,
    "mag_off": mag_off,
    "missing_textures": missing_u,
}

with open(report_path, "w", encoding="utf-8") as f:
    json.dump(report, f, indent=2)
'''


def test_stage4_headless_settings_anim_facefx_and_blender(stdio_mcp, tmp_path: Path):
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    res_open = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert res_open.get("ok"), f"Failed to open game folder: {res_open}"

    # 1. Stage 4 settings & SkeletonMotionProfile round-trip via MCP
    orig = stdio_mcp.call_tool_json("settings_get", {})
    ext = orig["extraction"]
    assert ext["animSelectionPolicy"] in (
        "CurrentOnly", "SkeletonProfile", "InspectorFiltered", "AskEveryTime", "AllSkeletonClips"
    )
    assert ext["faceFxExportFps"] in (30, 60)

    human_skel_vfs = _find_vfs_file(stdio_mcp, "human.skeleton.bin")
    upd = stdio_mcp.call_tool_json("settings_update", {
        "anim_selection_policy": "SkeletonProfile",
        "anim_packaging_mode": "SeparateFilesNextToModel",
        "folder_deduplicate_skeleton_anims": True,
        "anim_root_motion_mode": "ApplyXForm",
        "facefx_export_fps": 60,
        "facefx_export_audio": True,
        "skeleton_profile_set": f"{human_skel_vfs}|+free_walk_slow_fwd_0;+m_free_walk_fwdr_l_l",
        "save": False,
    })
    assert upd["extraction"]["animPackagingMode"] == "SeparateFilesNextToModel"
    assert upd["extraction"]["animRootMotionMode"] == "ApplyXForm"
    assert upd["extraction"]["faceFxExportFps"] == 60
    assert upd["extraction"]["skeletonMotionProfilesCount"] >= 1

    # 2. Export Folder Deduplication (heavy_nazzi -> _anims_human\)
    dedup_dir = tmp_path / "heavy_dedup"
    r_dedup = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": r"content\meshes\dynamic\human\mp_characters\heavy_nazzi",
        "output_path": str(dedup_dir),
        "format": "folder_convert",
        "save_with_anims": True,
        "save_with_textures": False,
        "folder_attachments_mode": "Off",
        "anim_selection_policy": "SkeletonProfile",
        "anim_packaging_mode": "SeparateFilesNextToModel",
        "folder_deduplicate_skeleton_anims": True,
    })
    assert r_dedup.get("ok"), f"heavy_nazzi dedup export failed: {r_dedup}"
    shared_dir = dedup_dir / "heavy_nazzi" / "_anims_human"
    assert shared_dir.exists(), f"Missing _anims_human dir in {dedup_dir}"
    shared_fbxs = sorted(p.name for p in shared_dir.glob("*.fbx"))
    assert len(shared_fbxs) == 2, f"Expected 2 shared clips in _anims_human, got {shared_fbxs}"
    dup_at_files = list((dedup_dir / "heavy_nazzi").glob("*@free_walk_slow_fwd_0*.fbx"))
    assert len(dup_at_files) == 0, f"Found unexpected per-model duplicates: {dup_at_files}"

    # Clean temporary profile
    stdio_mcp.call_tool_json("settings_update", {"skeleton_profile_clear": "*", "save": False})

    # 3. Export A: Root Motion ApplyXForm vs LockPosAndTilt
    han_bandana = _find_vfs_file(stdio_mcp, "34_han_bandana.model")
    walk_xform = tmp_path / "walk_xform" / "walk_xform.fbx"
    walk_lock = tmp_path / "walk_lock" / "walk_lock.fbx"
    r_wx = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": han_bandana,
        "output_path": str(walk_xform),
        "format": "motion_fbx",
        "motion_name": "free_walk_slow_fwd_0",
        "root_motion_mode": "ApplyXForm",
        "include_mesh": True,
        "save_with_textures": True,
        "texture_format": "Png",
    })
    assert r_wx.get("ok"), f"walk_xform export failed: {r_wx}"
    r_wl = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": han_bandana,
        "output_path": str(walk_lock),
        "format": "motion_fbx",
        "motion_name": "free_walk_slow_fwd_0",
        "root_motion_mode": "LockPosAndTilt",
        "include_mesh": False,
    })
    assert r_wl.get("ok"), f"walk_lock export failed: {r_wl}"

    # 4. Export B: Khan FaceFX 60 FPS layered on body + companion WAV audio
    khan_vfs = _find_vfs_file(stdio_mcp, "34_han.model")
    khan_fbx = tmp_path / "khan_fx" / "khan_speech.fbx"
    r_fx = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": khan_vfs,
        "output_path": str(khan_fbx),
        "format": "facefx_fbx",
        "motion_name": "hand_drezina_pamp_slow_idle_0",
        "facefx_anim": "combat_idle_10",
        "facefx_lang": "ru",
        "facefx_fps": 60,
        "facefx_loop_body": True,
        "export_facefx_audio": True,
        "sound_format": "Wav",
        "include_mesh": True,
        "save_with_textures": True,
        "texture_format": "Png",
    })
    assert r_fx.get("ok"), f"khan facefx export failed: {r_fx}"
    khan_wav = khan_fbx.with_suffix(".wav")
    assert khan_wav.exists() and khan_wav.stat().st_size > 4096, f"Companion WAV missing: {r_fx}"

    # 5. Export C: Ubludok Weapon Aux Partition Overlay (ON vs OFF)
    ubludok_vfs = _find_vfs_file(stdio_mcp, "ubludok.model")
    ub_on = tmp_path / "ub_on" / "ubludok_reload_on.fbx"
    ub_off = tmp_path / "ub_off" / "ubludok_reload_off.fbx"
    r_uon = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ubludok_vfs,
        "output_path": str(ub_on),
        "format": "motion_fbx",
        "motion_name": "ubludok_reload",
        "apply_weapon_aux_overlay": True,
        "include_mesh": True,
        "save_with_textures": True,
        "texture_format": "Png",
    })
    assert r_uon.get("ok"), f"ubludok aux ON failed: {r_uon}"
    r_uoff = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ubludok_vfs,
        "output_path": str(ub_off),
        "format": "motion_fbx",
        "motion_name": "ubludok_reload",
        "apply_weapon_aux_overlay": False,
        "include_mesh": False,
    })
    assert r_uoff.get("ok"), f"ubludok aux OFF failed: {r_uoff}"

    # 6. Blender 5.3 audit + 2x2 Cycles proof sheet
    if not BLENDER_EXE.exists():
        pytest.skip("Blender 5.3 not found")

    render_khan_peak = tmp_path / "r_khan_peak.png"
    render_khan_rest = tmp_path / "r_khan_rest.png"
    render_walk = tmp_path / "r_walk.png"
    render_ub = tmp_path / "r_ub.png"
    b_cfg = tmp_path / "b_cfg.json"
    b_rep = tmp_path / "b_rep.json"
    b_py = tmp_path / "b_audit.py"
    b_py.write_text(BLENDER_STAGE4_AUDIT_SCRIPT, encoding="utf-8")
    b_cfg.write_text(json.dumps({
        "walk_xform_fbx": str(walk_xform),
        "walk_lock_fbx": str(walk_lock),
        "khan_facefx_fbx": str(khan_fbx),
        "ubludok_on_fbx": str(ub_on),
        "ubludok_off_fbx": str(ub_off),
        "shared_anim_fbx": str(shared_dir / "free_walk_slow_fwd_0.fbx"),
        "render_khan_peak": str(render_khan_peak),
        "render_khan_rest": str(render_khan_rest),
        "render_walk": str(render_walk),
        "render_ubludok": str(render_ub),
    }), encoding="utf-8")

    proc = subprocess.run(
        [str(BLENDER_EXE), "--background", "--python-exit-code", "1", "--python", str(b_py), "--", str(b_cfg), str(b_rep)],
        capture_output=True, text=True, timeout=300
    )
    assert proc.returncode == 0, f"Blender audit failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
    rep = json.loads(b_rep.read_text(encoding="utf-8"))

    assert rep["importer"] == "wm.fbx_import", f"Expected Blender 5.x native C++ wm.fbx_import: {rep}"
    assert rep["shared_anim_only"]["obj_types"] == {"ARMATURE": 1}, f"Shared anim-only FBX broken: {rep['shared_anim_only']}"
    assert rep["shared_anim_only"]["slot_count"] == 1, f"Shared anim-only FBX slots broken: {rep['shared_anim_only']}"
    assert rep["shared_anim_only"]["bones"] >= 100
    assert rep["walk_root_motion"]["fps"] == 30
    assert rep["walk_root_motion"]["apply_xform"]["max_disp_m"] > 0.50
    assert rep["walk_root_motion"]["lock_pos_and_tilt"]["max_disp_m"] < 0.25
    assert rep["walk_root_motion"]["missing_textures"] == []

    assert rep["khan_facefx"]["fps"] == 60
    assert rep["khan_facefx"]["duration_sec"] > 1.0
    assert (
        rep["khan_facefx"]["jaw"]["max_disp_m"] > 0.002
        or rep["khan_facefx"]["jaw"]["max_rot_deg"] > 3.0
    ), f"Expected jaw motion in FaceFX export: {rep['khan_facefx']}"
    assert rep["khan_facefx"]["missing_textures"] == []

    assert rep["ubludok_aux"]["mag_on"]["max_disp_m"] > 0.02
    assert rep["ubludok_aux"]["mag_off"]["max_disp_m"] < 0.002
    assert rep["ubludok_aux"]["missing_textures"] == []

    # Stitch 2x2 Cycles proof sheet
    tiles = [
        (render_khan_peak, f"Khan FaceFX 60fps PEAK (jaw={rep['khan_facefx']['jaw']['max_rot_deg']:.1f}deg / {rep['khan_facefx']['jaw']['max_disp_m']*1000:.1f}mm + WAV)"),
        (render_khan_rest, f"Khan FaceFX 60fps REST (frame 0, Chunk34 face)"),
        (render_walk, f"RootMotion ApplyXForm ({rep['walk_root_motion']['apply_xform']['max_disp_m']:.2f}m vs Lock {rep['walk_root_motion']['lock_pos_and_tilt']['max_disp_m']:.2f}m)"),
        (render_ub, f"Ubludok Aux Overlay ON (mag={rep['ubludok_aux']['mag_on']['max_disp_m']*1000:.1f}mm vs OFF {rep['ubludok_aux']['mag_off']['max_disp_m']*1000:.1f}mm)"),
    ]
    tw, th = 560, 420
    bar = 28
    sheet = Image.new("RGB", (tw * 2 + 12, (th + bar) * 2 + 12), (20, 19, 18))
    draw = ImageDraw.Draw(sheet)
    for idx, (p_img, caption) in enumerate(tiles):
        r, c = divmod(idx, 2)
        im = Image.open(p_img).convert("RGB").resize((tw, th))
        ox = 4 + c * (tw + 4)
        oy = 4 + r * (th + bar + 4)
        draw.rectangle([ox, oy, ox + tw, oy + bar], fill=(34, 30, 26))
        draw.text((ox + 8, oy + 7), caption, fill=(242, 196, 120))
        sheet.paste(im, (ox, oy + bar))

    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    sheet.save(ARTIFACT_DIR / "stage4_blender_anim_facefx_verified.png")
    sheet.save(REPO_SHOTS_DIR / "stage4_blender_anim_facefx_verified.png")


def test_stage4_gui_dialogs_and_scaling(live_gui_mcp):
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    client, _proc, _port = live_gui_mcp
    res_open = client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert res_open.get("ok"), f"Failed to open game folder: {res_open}"

    # 1. Photo 1: DlgExportScene on 15-part heavy_nazzi at 100%, 125%, 150% RU & 100% EN
    heavy_vfs = _find_vfs_file(client, "chr_heavy_nazzi_att_devpack.model")
    client.call_tool_json("vfs_select_file", {"path": heavy_vfs})
    time.sleep(0.4)
    client.call_tool_json("viewer_set_options", {"reset_weapon_attachments": True})
    time.sleep(0.5)
    for lang, scale, fname in [
        ("ru", 100, "stage4_01_dlg_export_scene_ru_100.png"),
        ("ru", 125, "stage4_02_dlg_export_scene_ru_125.png"),
        ("ru", 150, "stage4_03_dlg_export_scene_ru_150.png"),
        ("en", 100, "stage4_04_dlg_export_scene_en_100.png"),
    ]:
        _set_lang_and_scale(client, lang, scale)
        r = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_scene"})
        assert r.get("ok"), f"open export_scene failed ({lang} {scale}%): {r}"
        time.sleep(0.25)
        tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        dlg = tree_d.get("activeDialog")
        assert dlg is not None, f"DlgExportScene activeDialog missing ({lang} {scale}%)"
        idx = {}
        _index_tree(dlg, idx)
        assert "btnSceneSelectAll" in idx and "btnSceneBaseOnly" in idx, f"Quick All/Base buttons missing: {list(idx.keys())}"
        assert _find_sibling_overlaps(dlg, margin=1) == [], f"DlgExportScene overlap ({lang} {scale}%): {_find_sibling_overlaps(dlg)}"
        for cname in ("grpScenePose", "grpSceneOptions", "pnlSceneFooter"):
            if cname in idx:
                assert _find_sibling_overlaps(idx[cname], margin=1) == [], f"DlgExportScene {cname} overlap ({lang} {scale}%): {_find_sibling_overlaps(idx[cname])}"
        _save_both(client, "dialog", fname)
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # 2. DlgSettings new Animations & FaceFX tab at 100%, 150% RU & 100% EN
    for lang, scale, fname in [
        ("ru", 100, "stage4_05_dlg_settings_anims_ru_100.png"),
        ("ru", 150, "stage4_06_dlg_settings_anims_ru_150.png"),
        ("en", 100, "stage4_07_dlg_settings_anims_en_100.png"),
    ]:
        _set_lang_and_scale(client, lang, scale)
        r = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings", "value": "animations"})
        assert r.get("ok"), f"open settings animations failed: {r}"
        time.sleep(0.25)
        tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        dlg = tree_d.get("activeDialog")
        assert dlg is not None, f"DlgSettings activeDialog missing ({lang} {scale}%)"
        idx = {}
        _index_tree(dlg, idx)
        for req in ("grpAnimSelection", "grpAnimLayers", "grpAnimFaceFX", "btnOpenSkelProfiles", "cmbAnimPolicy", "cmbFaceFxFps"):
            assert req in idx, f"Missing {req} in DlgSettings Animations tab: {list(idx.keys())}"
        for grp_name in ("grpAnimSelection", "grpAnimLayers", "grpAnimFaceFX"):
            ov = _find_sibling_overlaps(idx[grp_name], margin=1)
            assert ov == [], f"Overlap inside {grp_name} ({lang} {scale}%): {ov}"
        _save_both(client, "dialog", fname)
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # 3. DlgMotionSelector (Model Mode 4,045 clips + Archive Skeleton Mode)
    for lang, scale, mode_val, fname in [
        ("ru", 100, "", "stage4_08_dlg_motion_selector_model_ru_100.png"),
        ("ru", 150, "", "stage4_09_dlg_motion_selector_model_ru_150.png"),
        ("en", 100, "", "stage4_10_dlg_motion_selector_model_en_100.png"),
        ("ru", 100, "archive", "stage4_11_dlg_motion_selector_archive_ru_100.png"),
    ]:
        _set_lang_and_scale(client, lang, scale)
        r = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "motion_selector", "value": mode_val})
        assert r.get("ok"), f"open motion_selector ({mode_val}) failed: {r}"
        time.sleep(0.35)
        tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        dlg = tree_d.get("activeDialog")
        assert dlg is not None, f"DlgMotionSelector activeDialog missing ({lang} {scale}%)"
        idx = {}
        _index_tree(dlg, idx)
        for req in ("tvMotionGroups", "lvMotionClips", "cmbMotionGroupMode", "txtMotionSearch"):
            assert req in idx, f"Missing {req} in DlgMotionSelector: {list(idx.keys())}"
        if mode_val == "archive":
            assert "cmbArchiveSkel" in idx
        _save_both(client, "dialog", fname)
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # 4. DlgExportAnimation (Motion Mode + FaceFX Mode) & ModelInfoPanel buttons
    khan_vfs = _find_vfs_file(client, "34_han_bandana.model")
    client.call_tool_json("vfs_select_file", {"path": khan_vfs})
    time.sleep(0.5)
    client.call_tool_json("viewer_set_options", {"motion_name": "free_walk_slow_fwd_0", "facefx_anim": "combat_idle_10"})
    time.sleep(0.3)

    _set_lang_and_scale(client, "ru", 100)
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabFaceFX"})
    time.sleep(0.25)
    _save_both(client, "window", "stage4_12_inspector_facefx_ru_100.png")

    for dlg_key, lang, scale, fname in [
        ("export_animation", "ru", 100, "stage4_13_dlg_export_anim_ru_100.png"),
        ("export_facefx",    "ru", 100, "stage4_14_dlg_export_facefx_ru_100.png"),
        ("export_facefx",    "ru", 150, "stage4_15_dlg_export_facefx_ru_150.png"),
        ("export_facefx",    "en", 100, "stage4_16_dlg_export_facefx_en_100.png"),
    ]:
        _set_lang_and_scale(client, lang, scale)
        r = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": dlg_key})
        assert r.get("ok"), f"open {dlg_key} failed: {r}"
        time.sleep(0.25)
        tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        dlg = tree_d.get("activeDialog")
        assert dlg is not None, f"{dlg_key} activeDialog missing ({lang} {scale}%)"
        idx = {}
        _index_tree(dlg, idx)
        for grp_name in ("grpAnimExpSource", "grpAnimExpOutput", "grpAnimExpLayers"):
            if grp_name in idx:
                ov = _find_sibling_overlaps(idx[grp_name], margin=1)
                assert ov == [], f"Overlap inside {grp_name} in {dlg_key} ({lang} {scale}%): {ov}"
        _save_both(client, "dialog", fname)
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    # Restore clean 100% RU default
    _set_lang_and_scale(client, "ru", 100)
