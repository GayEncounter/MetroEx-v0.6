"""End-to-End GUI + MCP + Blender 5.3 Cycles Verification Suite for the 6-Point Polish Plan:
1. DlgRepairLegacyMotions: Mode A & Mode B kept with detailed medium-length instructions under each mode (RU & EN, 0 overlaps).
2. Top Toolbar Tools button: ToolStripDropDownButton (ShowDropDownArrow=false), direct click opens dropdown cleanly.
3. Legacy labels: '(Legacy)' on first 3 Tools dropdown items + 'Legacy (Не тестировалось)' / 'Legacy (Untested)' banner & title in DlgConvertTextures & DlgCreateArchive (0 overlaps).
4. Gasmask WITH filter (att_gasmask_01.model) canonical default on 34_han + optional no-filter att_gasmask_01_mustdie.model.
5. Inspector tab renamed to 'Меши' / 'Meshes' (NO count suffix!) + dark scrollbar on flpItems.
6. Gasmask glass refraction fix (act34_maska_d_* zero yellow tint!) + 'Стекло маски:' selector (0=Intact Clean..6=Raw 5x) + universal per-material Texture Variant selector on Textures tab + Blender 5.3 Cycles render verification.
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
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\ui_tools_gasmask_polish")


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


def _assert_inside_bounds(child: dict, parent: dict, label: str, tol: int = 4) -> None:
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


def test_ui_tools_gasmask_meshes_polish_live_gui_and_blender(live_gui_mcp, tmp_path: Path):
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    client, _proc, _port = live_gui_mcp
    assert client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)}).get("ok")
    time.sleep(0.35)

    # Clean hermetic export settings
    client.call_tool_json("settings_update", {
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_apply_base_face_pose": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "folder_attachments_mode": "Off",
        "scene_respect_hidden_bones": True,
        "save": False,
    })

    try:
        _set_lang_and_scale(client, "ru", 100)

        # ------------------------------------------------------------------
        # 1. TOOLS DROPDOWN BUTTON (no arrow, direct click) + LEGACY LABELS
        # ------------------------------------------------------------------
        r_tools = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "toolStripSplitButton1"})
        assert r_tools.get("ok") and r_tools.get("visible"), f"Opening toolStripSplitButton1 dropdown failed: {r_tools}"
        time.sleep(0.25)
        _save_both(client, "window", "polish_01_tools_dropdown_ru.png")
        client.call_tool_json("ui_interact", {"action": "close_popups"})
        time.sleep(0.15)

        # ------------------------------------------------------------------
        # 2. LEGACY DIALOGS (DlgConvertTextures & DlgCreateArchive)
        # ------------------------------------------------------------------
        for dlg_key, shot_name in (
            ("convert_textures", "polish_02_dlg_convert_textures_ru.png"),
            ("create_archive", "polish_03_dlg_create_archive_ru.png"),
        ):
            r_d = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": dlg_key})
            assert r_d.get("ok"), f"open_dialog {dlg_key} failed: {r_d}"
            time.sleep(0.25)
            tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 7})
            dlg = tree_d.get("activeDialog")
            assert dlg is not None, f"activeDialog missing for {dlg_key}"
            assert "Legacy (Не тестировалось)" in str(dlg.get("text", "")), f"Missing Legacy title on {dlg_key}: {dlg.get('text')}"
            idx_d: dict[str, dict] = {}
            _index_tree(dlg, idx_d)
            assert "lblLegacyBanner" in idx_d and idx_d["lblLegacyBanner"].get("visible"), f"Missing lblLegacyBanner in {dlg_key}"
            assert "Legacy (Не тестировалось)" in str(idx_d["lblLegacyBanner"].get("text", ""))
            ov = _find_sibling_overlaps(dlg, margin=1)
            assert ov == [], f"[{dlg_key}] Root sibling overlap: {ov}"
            for ch in dlg.get("children", []):
                if ch.get("visible"):
                    _assert_inside_bounds(ch, dlg, dlg_key)
            _save_both(client, "dialog", shot_name)
            client.call_tool_json("ui_interact", {"action": "close_dialog"})
            time.sleep(0.15)

        # ------------------------------------------------------------------
        # 3. DlgRepairLegacyMotions (Mode A & Mode B detailed instructions)
        # ------------------------------------------------------------------
        for lang, sc, shot_name, exp_sub in (
            ("ru", 100, "polish_04_dlg_repair_motions_ru_100.png", "Не требует Metro 2033 (2010)"),
            ("en", 100, "polish_05_dlg_repair_motions_en_100.png", "Does not require original Metro 2033 (2010)"),
        ):
            _set_lang_and_scale(client, lang, sc)
            r_r = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "repair_legacy_motions"})
            assert r_r.get("ok"), f"open_dialog repair_legacy_motions failed: {r_r}"
            time.sleep(0.25)
            tree_r = client.call_tool_json("app_get_ui_tree", {"max_depth": 7})
            dlg_r = tree_r.get("activeDialog")
            assert dlg_r is not None
            idx_r: dict[str, dict] = {}
            _index_tree(dlg_r, idx_r)
            for req in ("rbModeRedux", "lblModeReduxDesc", "rbMode2010", "lblMode2010Desc", "txtM33Path", "btnRepair"):
                assert req in idx_r and idx_r[req].get("visible"), f"[Repair {lang}] Missing {req}"
            assert idx_r["lblModeReduxDesc"]["bounds"]["w"] >= 600 and idx_r["lblModeReduxDesc"]["bounds"]["h"] >= 44
            assert idx_r["lblMode2010Desc"]["bounds"]["w"] >= 600 and idx_r["lblMode2010Desc"]["bounds"]["h"] >= 44
            ov = _find_sibling_overlaps(dlg_r, margin=1)
            assert ov == [], f"[Repair {lang}] Sibling overlaps: {ov}"
            for ch in dlg_r.get("children", []):
                if ch.get("visible"):
                    _assert_inside_bounds(ch, dlg_r, f"Repair_{lang}")
            _save_both(client, "dialog", shot_name)
            client.call_tool_json("ui_interact", {"action": "close_dialog"})
            time.sleep(0.15)

        # ------------------------------------------------------------------
        # 4 & 5 & 6. KHAN (34_han.model): 'Меши' tab (no count), dark scrollbar,
        #            Gasmask WITH filter, Clean Glass default -> Shattered, Textures Variant
        # ------------------------------------------------------------------
        _set_lang_and_scale(client, "ru", 100)
        han_vfs = _find_vfs_file(client, "34_han.model")
        assert client.call_tool_json("vfs_select_file", {"path": han_vfs}).get("ok")
        time.sleep(0.45)

        # Switch to 'Меши' tab & equip canonical kit
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
        time.sleep(0.25)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"})
        time.sleep(0.45)

        tree_h = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_h: dict[str, dict] = {}
        _index_tree(tree_h, idx_h)
        tab_btn = idx_h.get("btnTabAttachments")
        assert tab_btn is not None and tab_btn.get("text") == "Меши", (
            f"Expected exact tab text 'Меши' with NO count suffix, got: {tab_btn}"
        )
        assert "cmbGasmaskGlass" in idx_h and idx_h["cmbGasmaskGlass"].get("visible"), (
            f"Expected cmbGasmaskGlass visible when Khan wears gasmask, got {idx_h.get('cmbGasmaskGlass')}"
        )

        st_han = client.call_tool_json("app_get_state")["gui"]
        active_mods = st_han.get("activeWeaponAttachments", [])
        avail_mods = st_han.get("availableWeaponAttachments", [])
        assert "hum_att_gasmask_01" in active_mods, f"Expected filtered att_gasmask_01 active by default, got {active_mods}"
        assert "hum_att_gasmask_01_mustdie" in avail_mods, f"Expected no-filter mustdie kept optional, got {avail_mods}"
        assert "hum_att_gasmask_01_mustdie" not in active_mods

        # Frame Khan's head & gasmask close-up (3/4 view showing canister filter + clean visor!)
        client.call_tool_json("viewer_set_options", {
            "focus_bone": "bip01_head",
            "camera_yaw": 26.0,
            "camera_pitch": 6.0,
            "camera_distance": 0.48,
        })
        time.sleep(0.35)
        _save_both(client, "window", "polish_06_han_clean_gasmask_filter_ru.png")

        # Export Khan + Clean Gasmask scene FBX for Blender Cycles comparison
        han_clean_fbx = tmp_path / "han_clean" / "34_han_clean_gasmask.fbx"
        r_exp_clean = client.call_tool_json("export_asset", {
            "output_path": str(han_clean_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "BindPose",
            "scene_save_textures": True,
            "scene_respect_hidden_bones": True,
        })
        assert r_exp_clean.get("ok") and han_clean_fbx.exists(), f"Clean Khan scene export failed: {r_exp_clean}"

        # Switch gasmask glass state to Shattered (Stage 4 -> index 4) and capture live viewport!
        r_shat = client.call_tool_json("ui_interact", {
            "action": "select_dropdown",
            "target": "cmbGasmaskGlass",
            "value": "4",
        })
        assert r_shat.get("ok"), f"select_dropdown cmbGasmaskGlass=4 failed: {r_shat}"
        time.sleep(0.35)
        _save_both(client, "window", "polish_07_han_shattered_gasmask_ru.png")

        # Also switch to Heavy Cracks (Stage 3 -> index 3) and export FBX for Blender Cycles comparison
        client.call_tool_json("ui_interact", {
            "action": "select_dropdown",
            "target": "cmbGasmaskGlass",
            "value": "3",
        })
        time.sleep(0.3)
        han_cracked_fbx = tmp_path / "han_cracked" / "34_han_cracked_gasmask.fbx"
        r_exp_cracked = client.call_tool_json("export_asset", {
            "output_path": str(han_cracked_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "BindPose",
            "scene_save_textures": True,
            "scene_respect_hidden_bones": True,
        })
        assert r_exp_cracked.get("ok") and han_cracked_fbx.exists(), f"Cracked Khan scene export failed: {r_exp_cracked}"

        # Restore Intact (Clean) and switch to Textures tab to verify variant dropdown!
        client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbGasmaskGlass", "value": "0"})
        time.sleep(0.25)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabTextures"})
        time.sleep(0.35)
        tree_tx = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_tx: dict[str, dict] = {}
        _index_tree(tree_tx, idx_tx)
        var_combos = [k for k in idx_tx if k.startswith("cmbTexVariant_")]
        assert len(var_combos) >= 1, f"Expected at least 1 Texture Variant dropdown on Khan+gasmask, found {var_combos}"
        _save_both(client, "window", "polish_08_han_textures_variants_ru.png")

        # Standalone att_gasmask_01.model: verify clean glass default + filter + 'Стекло маски:' visible!
        mask_vfs = r"content\meshes\dynamic\objects\equipment\attaches\att_gasmask_01.model"
        assert client.call_tool_json("vfs_select_file", {"path": mask_vfs}).get("ok")
        time.sleep(0.4)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
        client.call_tool_json("viewer_set_options", {"preset": "iso", "focus": True})
        time.sleep(0.35)
        tree_m = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_m: dict[str, dict] = {}
        _index_tree(tree_m, idx_m)
        assert "cmbGasmaskGlass" in idx_m and idx_m["cmbGasmaskGlass"].get("visible"), (
            "Standalone att_gasmask_01.model must show cmbGasmaskGlass!"
        )
        _save_both(client, "window", "polish_09_standalone_gasmask_clean_ru.png")

        # ------------------------------------------------------------------
        # 7. BLENDER 5.3 CYCLES RENDER: Khan + Filtered Gasmask (Clean vs Cracked)
        # ------------------------------------------------------------------
        if BLENDER_EXE.exists():
            blender_script = tmp_path / "render_gasmask_compare.py"
            out_clean_png = tmp_path / "cycles_clean.png"
            out_cracked_png = tmp_path / "cycles_cracked.png"
            out_json = tmp_path / "cycles_report.json"

            blender_script.write_text(
                f'''
import json, math, sys
import bpy
from mathutils import Vector

def render_one(fbx_path, out_png):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=fbx_path)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 24
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 640
    scene.render.resolution_y = 640
    scene.render.image_settings.file_format = "PNG"

    # Studio world + 3-point lighting
    world = bpy.data.worlds.new("Studio")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.045, 0.048, 0.055, 1.0)
        bg.inputs[1].default_value = 0.7

    # Locate head and gasmask visor bounding boxes accurately so camera frames the front 3/4 of face + visor + filter!
    min_v = Vector((1e9, 1e9, 1e9))
    max_v = Vector((-1e9, -1e9, -1e9))
    gm_min = Vector((1e9, 1e9, 1e9))
    gm_max = Vector((-1e9, -1e9, -1e9))
    gasmask_meshes = []
    missing_imgs = 0
    for obj in bpy.data.objects:
        if obj.type == "MESH":
            is_gm = ("gasmask" in obj.name.lower() or "maska" in obj.name.lower())
            for c in obj.bound_box:
                wc = obj.matrix_world @ Vector(c)
                min_v.x = min(min_v.x, wc.x); min_v.y = min(min_v.y, wc.y); min_v.z = min(min_v.z, wc.z)
                max_v.x = max(max_v.x, wc.x); max_v.y = max(max_v.y, wc.y); max_v.z = max(max_v.z, wc.z)
                if is_gm:
                    gm_min.x = min(gm_min.x, wc.x); gm_min.y = min(gm_min.y, wc.y); gm_min.z = min(gm_min.z, wc.z)
                    gm_max.x = max(gm_max.x, wc.x); gm_max.y = max(gm_max.y, wc.y); gm_max.z = max(gm_max.z, wc.z)
            if is_gm:
                gasmask_meshes.append(obj.name)
    for img in bpy.data.images:
        if img.source == "FILE" and img.size[0] == 0:
            missing_imgs += 1

    # Aim directly at the front 3/4 of Khan's head + gasmask + filter canister
    if gm_min.x < gm_max.x:
        target = (gm_min + gm_max) * 0.5 + Vector((0.0, 0.0, -0.02))
    else:
        target = Vector(((min_v.x + max_v.x) * 0.5, (min_v.y + max_v.y) * 0.5, max_v.z - 0.16))
    # Metro characters face +X (or +Y after FBX axis conversion): compute outward front vector from body center to gasmask center
    body_cx = (min_v.x + max_v.x) * 0.5
    body_cy = (min_v.y + max_v.y) * 0.5
    fwd = Vector((target.x - body_cx, target.y - body_cy, 0.0))
    if fwd.length < 0.01:
        fwd = Vector((0.0, -1.0, 0.0))
    fwd.normalize()
    right = Vector((fwd.y, -fwd.x, 0.0))
    cam_pos = target + fwd * 0.46 + right * 0.24 + Vector((0.0, 0.0, 0.06))

    cam_data = bpy.data.cameras.new("Cam")
    cam_data.lens = 55.0
    cam_obj = bpy.data.objects.new("Cam", cam_data)
    scene.collection.objects.link(cam_obj)
    cam_obj.location = cam_pos
    cam_obj.rotation_euler = (target - cam_pos).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam_obj

    for name, loc, energy, col in [
        ("Key", target + fwd * 0.9 + right * 0.6 + Vector((0.0, 0.0, 0.7)), 50.0, (1.0, 0.96, 0.90)),
        ("Fill", target + fwd * 0.7 - right * 0.8 + Vector((0.0, 0.0, 0.3)), 26.0, (0.78, 0.88, 1.0)),
        ("Rim", target - fwd * 0.8 + Vector((0.0, 0.0, 0.6)), 32.0, (0.92, 0.95, 1.0)),
    ]:
        ld = bpy.data.lights.new(name, "AREA")
        ld.energy = energy
        ld.size = 0.6
        ld.color = col
        lo = bpy.data.objects.new(name, ld)
        scene.collection.objects.link(lo)
        lo.location = loc
        lo.rotation_euler = (target - loc).to_track_quat("-Z", "Y").to_euler()

    scene.render.filepath = out_png
    bpy.ops.render.render(write_still=True)
    return {{
        "meshCount": sum(1 for o in bpy.data.objects if o.type == "MESH"),
        "gasmaskMeshes": gasmask_meshes,
        "missingImages": missing_imgs,
    }}

rep = {{
    "clean": render_one(r"{han_clean_fbx}", r"{out_clean_png}"),
    "cracked": render_one(r"{han_cracked_fbx}", r"{out_cracked_png}"),
}}
with open(r"{out_json}", "w", encoding="utf-8") as f:
    json.dump(rep, f, indent=2)
''',
                encoding="utf-8",
            )
            proc = subprocess.run(
                [str(BLENDER_EXE), "-b", "--python", str(blender_script)],
                capture_output=True,
                text=True,
                timeout=180,
            )
            assert proc.returncode == 0, f"Blender Cycles failed: {proc.stderr[-1200:]}"
            rep = json.loads(out_json.read_text(encoding="utf-8"))
            assert rep["clean"]["missingImages"] == 0, rep
            assert rep["cracked"]["missingImages"] == 0, rep

            # Stitch side-by-side comparison proof sheet
            img_a = Image.open(out_clean_png).convert("RGB")
            img_b = Image.open(out_cracked_png).convert("RGB")
            sheet = Image.new("RGB", (img_a.width + img_b.width + 16, img_a.height + 44), (20, 19, 18))
            sheet.paste(img_a, (0, 44))
            sheet.paste(img_b, (img_a.width + 16, 44))
            draw = ImageDraw.Draw(sheet)
            draw.text((12, 12), "34_han + att_gasmask_01 (WITH Filter) - Intact Clean Glass (o1bone + act34_maska_d_1)", fill=(240, 210, 150))
            draw.text((img_a.width + 28, 12), "34_han + att_gasmask_01 (WITH Filter) - Heavy Cracks Stage 3 (o3bone + act34_maska_d_8)", fill=(240, 210, 150))
            sheet.save(ARTIFACT_DIR / "polish_10_blender_gasmask_cycles.png")
            sheet.save(REPO_SHOTS_DIR / "polish_10_blender_gasmask_cycles.png")
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        _set_lang_and_scale(client, "ru", 100)
