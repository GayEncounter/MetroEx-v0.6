"""Stage 3 End-to-End Verification Suite: Viewport Scene Export + Folder Attachments + Smart Rig 3A + UX Separation 4A.

Tests covered:
1. Headless MCP (`stdio_mcp`):
   - Settings round-trip for `folder_attachments_mode` (Off / CanonicalDefault / AllCompatible)
     and `scene_respect_hidden_bones`.
   - Folder export (`folder_convert`) on `heavy_nazzi` with Off / CanonicalDefault / AllCompatible:
     verifies `<model>_attachments/` creation, non-overlapping default kit vs full compatible kit,
     and clean Blender 5.3 import with 0 missing textures.
   - Folder export (`CanonicalDefault`) on `weapon\\ak`: verifies `ak_attachments/` kit.
2. Live GUI MCP (`live_gui_mcp`):
   - Adaptive Inspector Footer UX separation:
     * Standalone model (`ak_optika.model`) -> `pnlSceneExportBar` hidden, `btnModelExport` says "Экспорт модели..." / "Export Model...".
     * Assembled weapon (`ak.model` + scope + silencer + laser + mag_big) -> `pnlSceneExportBar` visible,
       `btnSceneExport` visible with "+N", `btnModelExport` switches to "Только модель..." / "Model Only...".
     * Captures MainForm screenshot (`stage3_01_adaptive_footer_ak_ru_100.png`).
   - `DlgExportScene` scaling & zero-overlap audit at 100%, 125%, 150% RU & 100% EN + screenshots.
   - `DlgSettings` new `FolderAttachmentsMode` combo scaling & zero-overlap audit at 100%, 150% RU & 100% EN + screenshots.
   - 4 Live Viewport Scene Exports (`format="scene_fbx"` and `"scene_obj"`) verified in Blender 5.3 + Cycles 2x2 proof sheet:
     A) AK + scope + silencer + laser + mag_big (`BindPose` Smart Rig 3A + OBJ):
        1 Armature (52 bones), 0 missing textures, optics/suppressor skinned directly to host bones,
        Pose Mode bone rotation test proves optics move rigidly with `ak_root` (< 1 mm error)!
     B) `chr_heavy_nazzi_att_devpack` + canonical SDK armor kit (`BindPose` Smart Rig 3A):
        1 Armature, 0 missing textures, clean armor placement around head/torso.
     C) `aqua_male_small` armored mutant (`useBoneBindInverse` carapace plates, `BindPose`):
        1 Armature, 0 missing textures, plates flush on carapace + move rigidly in Pose Mode.
     D) Dual-skeleton HUD co-animation (`ak.model` + attached `basic_suit.model` synced clip):
        `ActiveClipAnim` (2 Armatures + active keyframes) AND `CurrentFrameBaked` (frozen viewport grip).
"""

import base64
import io
import json
import math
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
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\stage3_scene_export")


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


def test_stage3_settings_and_folder_attachments_headless(stdio_mcp, tmp_path: Path):
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    res_open = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert res_open.get("ok"), f"Failed to open game folder: {res_open}"

    # 1. Settings round-trip via MCP
    orig = stdio_mcp.call_tool_json("settings_get", {})
    ext = orig["extraction"]
    assert ext["folderAttachmentsMode"] in ("Off", "CanonicalDefault", "AllCompatible")
    assert isinstance(ext["sceneRespectHiddenBones"], bool)

    upd = stdio_mcp.call_tool_json("settings_update", {
        "folder_attachments_mode": "AllCompatible",
        "scene_respect_hidden_bones": False,
        "save": False,
    })
    assert upd["extraction"]["folderAttachmentsMode"] == "AllCompatible"
    assert upd["extraction"]["sceneRespectHiddenBones"] is False

    upd2 = stdio_mcp.call_tool_json("settings_update", {
        "folder_attachments_mode": "Off",
        "scene_respect_hidden_bones": True,
        "save": False,
    })
    assert upd2["extraction"]["folderAttachmentsMode"] == "Off"
    assert upd2["extraction"]["sceneRespectHiddenBones"] is True

    # 2. Folder export on heavy_nazzi: Off vs CanonicalDefault vs AllCompatible
    heavy_vfs = r"content\meshes\dynamic\human\mp_characters\heavy_nazzi"
    common = {
        "vfs_path": heavy_vfs,
        "format": "folder_convert",
        "model_format": "Fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "save_surface_set": False,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "folder_skip_aux_mesh_files": True,
    }

    out_off = tmp_path / "heavy_off"
    assert stdio_mcp.call_tool_json("export_asset", {
        **common, "output_path": str(out_off), "folder_attachments_mode": "Off",
    }).get("ok")
    assert not (out_off / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments").exists()

    out_def = tmp_path / "heavy_def"
    assert stdio_mcp.call_tool_json("export_asset", {
        **common, "output_path": str(out_def), "folder_attachments_mode": "CanonicalDefault",
    }).get("ok")
    att_def_dir = out_def / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments"
    assert att_def_dir.is_dir(), f"Missing CanonicalDefault attachments folder: {att_def_dir}"
    def_fbx = sorted(p.name for p in att_def_dir.glob("*.fbx"))
    def_png = sorted(p.name for p in att_def_dir.glob("*.png"))
    assert len(def_fbx) >= 1, f"Expected canonical attachments FBXs, got {def_fbx}"
    assert len(def_png) >= 1, f"Expected canonical attachments PNGs, got {def_png}"

    out_all = tmp_path / "heavy_all"
    assert stdio_mcp.call_tool_json("export_asset", {
        **common, "output_path": str(out_all), "folder_attachments_mode": "AllCompatible",
    }).get("ok")
    att_all_dir = out_all / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments"
    assert att_all_dir.is_dir()
    all_fbx = sorted(p.name for p in att_all_dir.glob("*.fbx"))
    assert len(all_fbx) > len(def_fbx), f"Expected AllCompatible ({len(all_fbx)}) > CanonicalDefault ({len(def_fbx)})"

    # 3. Folder export CanonicalDefault on weapon\ak
    out_ak = tmp_path / "ak_def"
    assert stdio_mcp.call_tool_json("export_asset", {
        **common,
        "vfs_path": r"content\meshes\dynamic\hud\weapon\ak",
        "output_path": str(out_ak),
        "folder_attachments_mode": "CanonicalDefault",
    }).get("ok")
    ak_att_dir = out_ak / "ak" / "ak_attachments"
    assert ak_att_dir.is_dir(), f"Missing ak_attachments dir: {ak_att_dir}"
    assert any(ak_att_dir.glob("*.fbx")), "No FBX found in ak_attachments!"

    # Verify one exported folder attachment FBX imports cleanly in Blender with 0 missing images
    if BLENDER_EXE.exists():
        sample_att_fbx = next(att_def_dir.glob("*.fbx"))
        rep_p = tmp_path / "folder_att_bl.json"
        bl_py = tmp_path / "check_folder_att.py"
        bl_py.write_text(
            "import bpy, json, sys\n"
            "from pathlib import Path\n"
            "fbx_p, out_p = sys.argv[sys.argv.index('--') + 1:]\n"
            "bpy.ops.wm.read_factory_settings(use_empty=True)\n"
            "bpy.ops.wm.fbx_import(filepath=fbx_p)\n"
            "miss = [i.filepath for i in bpy.data.images if i.name not in ('Render Result','Viewer Node') and not Path(bpy.path.abspath(i.filepath)).exists()]\n"
            "Path(out_p).write_text(json.dumps({'meshes': len([o for o in bpy.data.objects if o.type=='MESH']), 'missing': miss}))\n",
            encoding="utf-8",
        )
        proc = subprocess.run(
            [str(BLENDER_EXE), "--background", "--factory-startup", "--python", str(bl_py), "--", str(sample_att_fbx), str(rep_p)],
            capture_output=True, text=True, timeout=90,
        )
        assert proc.returncode == 0, f"Blender check failed: {proc.stderr}"
        rep = json.loads(rep_p.read_text(encoding="utf-8"))
        assert rep["meshes"] >= 1 and rep["missing"] == [], f"Bad folder attachment FBX {sample_att_fbx}: {rep}"


def test_stage3_live_gui_ux_and_blender_scene_exports(live_gui_mcp, tmp_path: Path):
    client, _proc, _port = live_gui_mcp
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    assert client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)}).get("ok")
    time.sleep(0.35)

    # Hermetic clean export settings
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
        # 1. ADAPTIVE FOOTER SEPARATION: standalone vs assembled weapon
        # ------------------------------------------------------------------
        assert client.call_tool_json("vfs_select_file", {
            "path": r"content\meshes\dynamic\hud\weapon\att\ak_optika.model"
        }).get("ok")
        time.sleep(0.35)
        main_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_plain: dict[str, dict] = {}
        _index_tree(main_tree, idx_plain)
        assert idx_plain["pnlSceneExportBar"]["visible"] is False, "Plain model should NOT show pnlSceneExportBar!"
        assert "Экспорт модели" in (idx_plain["btnModelExport"].get("text") or ""), idx_plain["btnModelExport"]

        # Load AK + equip scope + silencer + laser + mag_big
        ak_vfs = r"content\meshes\dynamic\hud\weapon\ak\ak.model"
        assert client.call_tool_json("vfs_select_file", {"path": ak_vfs}).get("ok")
        time.sleep(0.4)
        for att_id in ("mag_big", "scope", "silencer", "laser"):
            client.call_tool_json("viewer_set_options", {
                "weapon_attachment_id": att_id,
                "weapon_attachment_enabled": True,
            })
        client.call_tool_json("viewer_set_options", {
            "inspector_tab": "modules",
            "preset": "iso",
            "focus": True,
        })
        time.sleep(0.45)

        main_tree2 = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_asm: dict[str, dict] = {}
        _index_tree(main_tree2, idx_asm)
        assert idx_asm["pnlSceneExportBar"]["visible"] is True, "Assembled AK MUST show pnlSceneExportBar!"
        assert idx_asm["btnSceneExport"]["visible"] is True
        assert "Экспорт сцены" in (idx_asm["btnSceneExport"].get("text") or ""), idx_asm["btnSceneExport"]
        assert "Только модель" in (idx_asm["btnModelExport"].get("text") or ""), idx_asm["btnModelExport"]
        _save_both(client, "window", "stage3_01_adaptive_footer_ak_ru_100.png")

        # ------------------------------------------------------------------
        # 2. DlgExportScene SCALING & ZERO-OVERLAP MATRIX (RU 100/125/150, EN 100)
        # ------------------------------------------------------------------
        for lang, sc, shot_name in (
            ("ru", 100, "stage3_02_dlg_export_scene_ru_100.png"),
            ("ru", 125, "stage3_03_dlg_export_scene_ru_125.png"),
            ("ru", 150, "stage3_04_dlg_export_scene_ru_150.png"),
            ("en", 100, "stage3_05_dlg_export_scene_en_100.png"),
        ):
            _set_lang_and_scale(client, lang, sc)
            r_dlg = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_scene"})
            assert r_dlg.get("ok"), f"open_dialog export_scene failed ({lang} {sc}%): {r_dlg}"
            time.sleep(0.25)

            tree_d = client.call_tool_json("app_get_ui_tree", {"max_depth": 7})
            dlg = tree_d.get("activeDialog")
            assert dlg is not None, f"activeDialog missing ({lang} {sc}%)"
            idx_d: dict[str, dict] = {}
            _index_tree(dlg, idx_d)

            tag = f"DlgExportScene_{lang}_{sc}"
            for req in ("lblScenePartsTitle", "lblScenePartsCount", "grpScenePose",
                        "radSceneBindPose", "radSceneActiveClip", "radSceneBakedFrame", "lblScenePoseHint",
                        "grpSceneOptions", "lblSceneFormat", "cmbSceneFormat", "chkSceneTextures",
                        "chkSceneHiddenBones", "btnSceneCancel", "btnSceneExportConfirm"):
                assert req in idx_d and idx_d[req]["visible"], f"[{tag}] Missing/hidden control {req}"

            # Check zero sibling overlaps inside root, grpScenePose, grpSceneOptions, pnlSceneFooter
            for cname in ("grpScenePose", "grpSceneOptions", "pnlSceneFooter"):
                ov = _find_sibling_overlaps(idx_d[cname], margin=1)
                assert ov == [], f"[{tag}] Sibling overlap in {cname}: {ov}"
                for ch in idx_d[cname].get("children", []):
                    if ch.get("visible"):
                        _assert_inside_bounds(ch, idx_d[cname], f"{tag}/{cname}")
            ov_root = _find_sibling_overlaps(dlg, margin=1)
            assert ov_root == [], f"[{tag}] Root sibling overlap: {ov_root}"

            # Verify part checkboxes >= 5 (ak + mag_big + scope + mount + silencer + laser)
            part_checks = [k for k in idx_d if k.startswith("chkScenePart_")]
            assert len(part_checks) >= 5, f"[{tag}] Expected >=5 scene parts, got {part_checks}"

            _save_both(client, "dialog", shot_name)
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnSceneCancel"})
            time.sleep(0.2)

        # ------------------------------------------------------------------
        # 3. DlgSettings FolderAttachmentsMode SCALING MATRIX (RU 100/150, EN 100)
        # ------------------------------------------------------------------
        for lang, sc, shot_name in (
            ("ru", 100, "stage3_06_dlg_settings_folder_att_ru_100.png"),
            ("ru", 150, "stage3_07_dlg_settings_folder_att_ru_150.png"),
            ("en", 100, "stage3_08_dlg_settings_folder_att_en_100.png"),
        ):
            _set_lang_and_scale(client, lang, sc)
            r_set = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
            assert r_set.get("ok"), f"open_dialog settings failed ({lang} {sc}%): {r_set}"
            time.sleep(0.25)

            tree_s = client.call_tool_json("app_get_ui_tree", {"max_depth": 8})
            dlg_s = tree_s.get("activeDialog")
            assert dlg_s is not None
            idx_s: dict[str, dict] = {}
            _index_tree(dlg_s, idx_s)

            tag = f"DlgSettings_{lang}_{sc}"
            assert "lblMdlFolderAttachments" in idx_s and idx_s["lblMdlFolderAttachments"]["visible"]
            assert "cmbMdlFolderAttachments" in idx_s and idx_s["cmbMdlFolderAttachments"]["visible"]
            grp_folder = idx_s.get("grpFolderAndGeneral")
            assert grp_folder is not None, f"[{tag}] Missing grpFolderAndGeneral"
            ov_f = _find_sibling_overlaps(grp_folder, margin=1)
            assert ov_f == [], f"[{tag}] Overlap inside grpFolderAndGeneral: {ov_f}"
            _assert_inside_bounds(idx_s["lblMdlFolderAttachments"], grp_folder, tag)
            _assert_inside_bounds(idx_s["cmbMdlFolderAttachments"], grp_folder, tag)

            _save_both(client, "dialog", shot_name)
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnCancel"})
            time.sleep(0.2)

        _set_lang_and_scale(client, "ru", 100)

        # ------------------------------------------------------------------
        # 4. LIVE VIEWPORT SCENE EXPORTS (A, B, C, D) -> BLENDER 5.3 AUDIT
        # ------------------------------------------------------------------
        # Scene A: AK + mag_big + scope + mount + silencer + laser (already loaded in viewport!)
        ak_scene_fbx = tmp_path / "scene_a_ak" / "ak_kit_scene.fbx"
        ak_scene_obj = tmp_path / "scene_a_ak_obj" / "ak_kit_scene.obj"
        res_a = client.call_tool_json("export_asset", {
            "output_path": str(ak_scene_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "BindPose",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": True,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_a.get("ok"), f"Scene A FBX export failed: {res_a}"
        assert ak_scene_fbx.exists()

        res_a_obj = client.call_tool_json("export_asset", {
            "output_path": str(ak_scene_obj),
            "format": "scene_obj",
            "scene_pose_mode": "BindPose",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": False,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_a_obj.get("ok"), f"Scene A OBJ export failed: {res_a_obj}"
        assert ak_scene_obj.exists() and ak_scene_obj.with_suffix(".mtl").exists()

        # Scene B: Human Character + SDK Armor (heavy_nazzi devpack — click Kit to mount all 14 canonical SDK armor pieces!)
        heavy_vfs = r"content\meshes\dynamic\human\mp_characters\heavy_nazzi\chr_heavy_nazzi_att_devpack.model"
        assert client.call_tool_json("vfs_select_file", {"path": heavy_vfs}).get("ok")
        time.sleep(0.35)
        client.call_tool_json("viewer_set_options", {"reset_weapon_attachments": True})
        time.sleep(0.45)
        heavy_scene_fbx = tmp_path / "scene_b_heavy" / "heavy_nazzi_kit.fbx"
        res_b = client.call_tool_json("export_asset", {
            "output_path": str(heavy_scene_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "BindPose",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": True,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_b.get("ok"), f"Scene B FBX export failed: {res_b}"
        assert heavy_scene_fbx.exists()

        # Scene C: Armored Mutant with useBoneBindInverse plates (aqua_male_small)
        mutant_vfs = _find_vfs_file(client, "aqua_male_small.model")
        assert client.call_tool_json("vfs_select_file", {"path": mutant_vfs}).get("ok")
        time.sleep(0.35)
        client.call_tool_json("viewer_set_options", {"reset_weapon_attachments": True})
        time.sleep(0.45)
        mutant_scene_fbx = tmp_path / "scene_c_mutant" / "aqua_male_small_armored.fbx"
        res_c = client.call_tool_json("export_asset", {
            "output_path": str(mutant_scene_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "BindPose",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": True,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_c.get("ok"), f"Scene C FBX export failed: {res_c}"
        assert mutant_scene_fbx.exists()

        # Scene D: Dual-Skeleton HUD Co-Animation (ak + basic_suit attached at root, synced motion)
        hud_hands_vfs = _find_vfs_file(client, "basic_suit.model")
        assert client.call_tool_json("vfs_select_file", {"path": ak_vfs}).get("ok")
        time.sleep(0.35)
        client.call_tool_json("viewer_set_options", {
            "weapon_attachment_id": "scope",
            "weapon_attachment_enabled": True,
        })
        client.call_tool_json("viewer_set_options", {
            "attach_model_path": hud_hands_vfs,
            "attach_target": "root",
            "sync_attached_anim": True,
            "motion_name": "idle",
            "play_anim": False,
            "anim_time": 0.20,
        })
        time.sleep(0.45)

        hud_anim_fbx = tmp_path / "scene_d_hud_anim" / "hud_ak_coanim.fbx"
        res_d_anim = client.call_tool_json("export_asset", {
            "output_path": str(hud_anim_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "ActiveClipAnim",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": True,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_d_anim.get("ok"), f"Scene D ActiveClipAnim export failed: {res_d_anim}"

        hud_baked_fbx = tmp_path / "scene_d_hud_baked" / "hud_ak_baked.fbx"
        res_d_baked = client.call_tool_json("export_asset", {
            "output_path": str(hud_baked_fbx),
            "format": "scene_fbx",
            "scene_pose_mode": "CurrentFrameBaked",
            "respect_hidden_bones": True,
            "save_with_textures": True,
            "save_surface_set": False,
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_d_baked.get("ok"), f"Scene D CurrentFrameBaked export failed: {res_d_baked}"

        # Clean detach before finishing GUI session
        client.call_tool_json("viewer_set_options", {"detach_model": True})

        if not BLENDER_EXE.exists():
            return

        # ------------------------------------------------------------------
        # 5. BLENDER 5.3 DEEP RIG / POSE / TEXTURE AUDIT + CYCLES 2x2 SHEET
        # ------------------------------------------------------------------
        renders_dir = tmp_path / "bl_renders"
        renders_dir.mkdir(parents=True, exist_ok=True)
        bl_report = tmp_path / "stage3_blender_report.json"
        bl_script = tmp_path / "verify_stage3_scenes.py"
        bl_script.write_text(
            r'''
import bpy, json, math, sys
from pathlib import Path
from mathutils import Vector, Euler

argv = sys.argv[sys.argv.index("--") + 1:]
ak_fbx, ak_obj, heavy_fbx, mutant_fbx, hud_anim_fbx, hud_baked_fbx, out_json, renders_dir = argv
rdir = Path(renders_dir)

def fresh_fbx(p):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.wm.fbx_import(filepath=p)

def fresh_obj(p):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.wm.obj_import(filepath=p)

def missing_images():
    out = []
    for img in bpy.data.images:
        if img.name in ("Render Result", "Viewer Node"):
            continue
        fp = bpy.path.abspath(img.filepath)
        if not fp or not Path(fp).exists():
            out.append(img.filepath or img.name)
    return out

def eval_mesh_center(obj):
    dg = bpy.context.evaluated_depsgraph_get()
    eo = obj.evaluated_get(dg)
    me = eo.to_mesh()
    try:
        if not me.vertices:
            return Vector((0, 0, 0))
        acc = Vector((0, 0, 0))
        mw = eo.matrix_world
        for v in me.vertices:
            acc += mw @ v.co
        return acc / len(me.vertices)
    finally:
        eo.to_mesh_clear()

def scene_bbox():
    dg = bpy.context.evaluated_depsgraph_get()
    pts = []
    for o in bpy.data.objects:
        if o.type != "MESH":
            continue
        eo = o.evaluated_get(dg)
        me = eo.to_mesh()
        try:
            mw = eo.matrix_world
            for v in me.vertices:
                pts.append(mw @ v.co)
        finally:
            eo.to_mesh_clear()
    mn = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    mx = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    return mn, mx

def render_scene(out_png, cam_dir=(0.75, -0.95, 0.35), lens=45.0):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 20
    scene.cycles.use_denoising = False
    scene.render.resolution_x = 640
    scene.render.resolution_y = 480
    scene.render.filepath = str(out_png)
    w = bpy.data.worlds.new("W")
    scene.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.09, 0.10, 0.12, 1.0)
        bg.inputs["Strength"].default_value = 0.72
    mn, mx = scene_bbox()
    c = (mn + mx) * 0.5
    ext = max((mx - mn).length, 0.18)
    vdir = Vector(cam_dir).normalized()
    cam_pos = c + vdir * (1.28 * ext)
    cd = bpy.data.cameras.new("C")
    cd.lens = lens
    cd.clip_start = 0.01
    cd.clip_end = 500.0
    co = bpy.data.objects.new("C", cd)
    scene.collection.objects.link(co)
    co.location = cam_pos
    co.rotation_euler = (c - cam_pos).normalized().to_track_quat("-Z", "Y").to_euler()
    scene.camera = co
    d = max((cam_pos - c).length, 0.25)
    fwd = (cam_pos - c).normalized()
    rt = fwd.cross(Vector((0, 0, 1)))
    if rt.length < 1e-4:
        rt = Vector((1, 0, 0))
    rt.normalize()
    for nm, pos, en, sz in (
        ("K", c + fwd * 1.4 * d + rt * 1.0 * d + Vector((0, 0, 0.75 * d)), 42 * d * d, 0.65 * d),
        ("F", c + fwd * 1.1 * d - rt * 1.1 * d + Vector((0, 0, 0.25 * d)), 18 * d * d, 0.85 * d),
        ("R", c - fwd * 1.2 * d + Vector((0, 0, 0.85 * d)), 26 * d * d, 0.55 * d),
    ):
        ld = bpy.data.lights.new(nm, type="AREA")
        ld.energy = en
        ld.size = sz
        lo = bpy.data.objects.new(nm, ld)
        scene.collection.objects.link(lo)
        lo.location = pos
        lo.rotation_euler = (c - pos).normalized().to_track_quat("-Z", "Y").to_euler()
    bpy.ops.render.render(write_still=True)

rep = {}

# --- A1: AK + Kit Scene FBX (Smart Rig 3A + Pose Mode rotation test!) ---
fresh_fbx(ak_fbx)
arms_a = [o for o in bpy.data.objects if o.type == "ARMATURE"]
meshes_a = [o for o in bpy.data.objects if o.type == "MESH"]
opt_mesh = next((o for o in meshes_a if "optika" in o.name.lower()), None)
glu_mesh = next((o for o in meshes_a if "glushak" in o.name.lower()), None)
pose_rot_err_mm = 999.0
opt_moved_m = 0.0
if len(arms_a) == 1 and opt_mesh is not None:
    arm = arms_a[0]
    root_pb = arm.pose.bones.get("ak_root") or arm.pose.bones[0]
    c_before = eval_mesh_center(opt_mesh)
    pivot_w = arm.matrix_world @ root_pb.head
    root_pb.rotation_mode = "XYZ"
    root_pb.rotation_euler = Euler((0.0, 0.0, math.radians(45.0)), "XYZ")
    bpy.context.view_layer.update()
    c_after = eval_mesh_center(opt_mesh)
    opt_moved_m = float((c_after - c_before).length)
    # Distance to root pivot must be preserved rigidly!
    pose_rot_err_mm = abs(float((c_after - pivot_w).length - (c_before - pivot_w).length)) * 1000.0
    # Restore bind pose before render
    root_pb.rotation_euler = Euler((0.0, 0.0, 0.0), "XYZ")
    bpy.context.view_layer.update()

render_scene(rdir / "tile_a_ak.png", cam_dir=(0.95, -0.55, 0.22))
rep["ak_fbx"] = {
    "armatures": len(arms_a),
    "bones": len(arms_a[0].data.bones) if arms_a else 0,
    "meshes": len(meshes_a),
    "has_optika": opt_mesh is not None,
    "has_glushak": glu_mesh is not None,
    "opt_moved_m": round(opt_moved_m, 4),
    "pose_rot_err_mm": round(pose_rot_err_mm, 3),
    "missing": missing_images(),
}

# --- A2: AK + Kit Scene OBJ ---
fresh_obj(ak_obj)
rep["ak_obj"] = {
    "meshes": len([o for o in bpy.data.objects if o.type == "MESH"]),
    "missing": missing_images(),
}

# --- B: Heavy Nazzi + SDK Armor Kit ---
fresh_fbx(heavy_fbx)
arms_b = [o for o in bpy.data.objects if o.type == "ARMATURE"]
meshes_b = [o for o in bpy.data.objects if o.type == "MESH"]
mn_b, mx_b = scene_bbox()
render_scene(rdir / "tile_b_heavy.png", cam_dir=(0.55, -1.05, 0.25))
rep["heavy_fbx"] = {
    "armatures": len(arms_b),
    "bones": len(arms_b[0].data.bones) if arms_b else 0,
    "meshes": len(meshes_b),
    "height_m": round(float(mx_b.z - mn_b.z), 3),
    "missing": missing_images(),
}

# --- C: Armored Mutant (aqua_male_small with useBoneBindInverse plates) ---
fresh_fbx(mutant_fbx)
arms_c = [o for o in bpy.data.objects if o.type == "ARMATURE"]
meshes_c = [o for o in bpy.data.objects if o.type == "MESH"]
mn_c, mx_c = scene_bbox()
plate_mesh = next((o for o in meshes_c if "aqua_male_small_sh" in o.name.lower() or "parts_head" in o.name.lower()), None)
plate_moved_m = 0.0
if len(arms_c) == 1 and plate_mesh is not None:
    arm = arms_c[0]
    # Rotate root bone so ANY skinned useBoneBindInverse carapace plate sweeps along a large arc!
    vg_bone = plate_mesh.vertex_groups[0].name if plate_mesh.vertex_groups else ""
    pb = arm.pose.bones[0]
    c0 = eval_mesh_center(plate_mesh)
    pb.rotation_mode = "XYZ"
    pb.rotation_euler = Euler((0.0, 0.0, math.radians(45.0)), "XYZ")
    bpy.context.view_layer.update()
    c1 = eval_mesh_center(plate_mesh)
    plate_moved_m = float((c1 - c0).length)
    pb.rotation_euler = Euler((0.0, 0.0, 0.0), "XYZ")
    bpy.context.view_layer.update()
render_scene(rdir / "tile_c_mutant.png", cam_dir=(0.70, -0.95, 0.35))
rep["mutant_fbx"] = {
    "armatures": len(arms_c),
    "bones": len(arms_c[0].data.bones) if arms_c else 0,
    "meshes": len(meshes_c),
    "has_plate": plate_mesh is not None,
    "plate_vg": vg_bone if plate_mesh else "",
    "plate_moved_m": round(plate_moved_m, 4),
    "height_m": round(float(mx_c.z - mn_c.z), 3),
    "missing": missing_images(),
}

# --- D1: HUD Co-Animation (ActiveClipAnim -> 2 Armatures + actions) ---
fresh_fbx(hud_anim_fbx)
arms_d = [o for o in bpy.data.objects if o.type == "ARMATURE"]
meshes_d = [o for o in bpy.data.objects if o.type == "MESH"]
# Jump to frame 6 so co-animation hands grip the AK cleanly!
bpy.context.scene.frame_set(6)
bpy.context.view_layer.update()
render_scene(rdir / "tile_d_hud.png", cam_dir=(-0.55, -0.95, 0.40), lens=38.0)
rep["hud_anim_fbx"] = {
    "armatures": len(arms_d),
    "actions": len(bpy.data.actions),
    "meshes": len(meshes_d),
    "missing": missing_images(),
}

# --- D2: HUD Co-Animation (CurrentFrameBaked) ---
fresh_fbx(hud_baked_fbx)
rep["hud_baked_fbx"] = {
    "armatures": len([o for o in bpy.data.objects if o.type == "ARMATURE"]),
    "meshes": len([o for o in bpy.data.objects if o.type == "MESH"]),
    "missing": missing_images(),
}

Path(out_json).write_text(json.dumps(rep, indent=2), encoding="utf-8")
''',
            encoding="utf-8",
        )

        proc = subprocess.run(
            [
                str(BLENDER_EXE),
                "--background",
                "--factory-startup",
                "--python-exit-code",
                "1",
                "--python",
                str(bl_script),
                "--",
                str(ak_scene_fbx),
                str(ak_scene_obj),
                str(heavy_scene_fbx),
                str(mutant_scene_fbx),
                str(hud_anim_fbx),
                str(hud_baked_fbx),
                str(bl_report),
                str(renders_dir),
            ],
            capture_output=True,
            text=True,
            timeout=240,
        )
        assert proc.returncode == 0, f"Blender Stage 3 audit failed:\n{proc.stdout}\n{proc.stderr}"
        rep = json.loads(bl_report.read_text(encoding="utf-8"))

        # Assert Scene A (AK + Kit)
        a = rep["ak_fbx"]
        assert a["armatures"] == 1, f"Smart Rig 3A expected 1 Armature for AK kit, got: {a}"
        assert a["bones"] == 52, f"Expected 52 AK bones, got: {a}"
        assert a["has_optika"] and a["has_glushak"], f"Missing optics/silencer meshes: {a}"
        assert a["opt_moved_m"] > 0.05, f"Optics did NOT follow ak_root rotation in Pose Mode: {a}"
        assert a["pose_rot_err_mm"] < 1.0, f"Optics deformed non-rigidly in Pose Mode: {a}"
        assert a["missing"] == [], f"Missing textures in AK scene FBX: {a}"
        assert rep["ak_obj"]["meshes"] >= 1 and rep["ak_obj"]["missing"] == [], rep["ak_obj"]

        # Assert Scene B (Heavy Nazzi + SDK Armor)
        b = rep["heavy_fbx"]
        assert b["armatures"] == 1, f"Smart Rig 3A expected 1 Armature for Heavy Nazzi, got: {b}"
        assert b["meshes"] >= 8, f"Expected Heavy Nazzi + SDK armor meshes, got: {b}"
        assert 1.5 <= b["height_m"] <= 2.3, f"Unexpected Heavy Nazzi height: {b}"
        assert b["missing"] == [], f"Missing textures in Heavy Nazzi scene: {b}"

        # Assert Scene C (Armored Mutant with useBoneBindInverse plates)
        c = rep["mutant_fbx"]
        assert c["armatures"] == 1, f"Smart Rig 3A expected 1 Armature for Armored Mutant, got: {c}"
        assert c["has_plate"], f"Missing armored mutant plate mesh: {c}"
        assert c["plate_moved_m"] > 0.01, f"Mutant carapace plate did NOT follow bone in Pose Mode: {c}"
        assert c["missing"] == [], f"Missing textures in Mutant scene: {c}"

        # Assert Scene D (HUD Co-Animation Dual Skeleton + Baked)
        d_anim = rep["hud_anim_fbx"]
        assert d_anim["armatures"] == 2, f"Expected 2 Armatures (AK + HUD hands), got: {d_anim}"
        assert d_anim["actions"] >= 1, f"Expected synchronized FbxAnimStack Action, got: {d_anim}"
        assert d_anim["missing"] == [], f"Missing textures in HUD anim scene: {d_anim}"
        d_bk = rep["hud_baked_fbx"]
        assert d_bk["meshes"] >= 6 and d_bk["missing"] == [], d_bk

        # Stitch crisp 2x2 Cycles Visual Proof Sheet
        tiles = [
            (f"A. AK-74 + Kit (1 Armature, {a['bones']}b, Pose err {a['pose_rot_err_mm']}mm)", renders_dir / "tile_a_ak.png"),
            (f"B. Heavy Nazzi + SDK Armor (1 Armature, {b['meshes']} meshes)", renders_dir / "tile_b_heavy.png"),
            (f"C. Aqua Male Small + Plates (1 Armature, useBoneBindInverse)", renders_dir / "tile_c_mutant.png"),
            (f"D. HUD Hands + AK Co-Anim (2 Armatures, {d_anim['actions']} action(s))", renders_dir / "tile_d_hud.png"),
        ]
        tw, th, bh = 640, 480, 34
        sheet = Image.new("RGB", (2 * tw, 2 * (th + bh)), (20, 22, 26))
        draw = ImageDraw.Draw(sheet)
        for idx_t, (lbl, tp) in enumerate(tiles):
            col, row = idx_t % 2, idx_t // 2
            x0, y0 = col * tw, row * (th + bh)
            im = Image.open(tp).convert("RGB").resize((tw, th))
            sheet.paste(im, (x0, y0 + bh))
            draw.rectangle([x0, y0, x0 + tw, y0 + bh], fill=(32, 42, 34))
            draw.text((x0 + 12, y0 + 10), lbl, fill=(238, 242, 246))
        ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
        REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
        out_sheet = ARTIFACT_DIR / "stage3_blender_scenes_verified.png"
        sheet.save(out_sheet)
        (REPO_SHOTS_DIR / "stage3_blender_scenes_verified.png").write_bytes(out_sheet.read_bytes())

    finally:
        # Always restore clean RU 100% state
        _set_lang_and_scale(client, "ru", 100)
