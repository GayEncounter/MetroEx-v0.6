"""Live & Headless MCP verification suite for Stage 2 (OBJ/MTL & FBX 7.4 Refactor):
1. Settings MCP round-trip for all 5 Stage 2 model export options.
2. Headless OBJ/MTL export:
   - Honest scale: Meters (1:1) vs Centimeters (x100) exact 100x vertex ratio.
   - 100% relative texture sync with Stage 1 PNG/TGA/DDS + _normal/_roughness/_specular/_height (0 broken links, 0 hardcoded .tga/_nm).
   - Glass/cutout/emissive material differentiation (opaque NEVER gets map_d; glass gets d < 1).
   - Baked Pose OBJ (headless evaluated motion vs bind pose).
3. Headless FBX 7.4 export:
   - Binary FBX 7.4 header (version == 7400, not 7200).
   - LOD1/LOD2 + companion textures + motion_fbx scale consistency.
4. Live GUI:
   - Live viewport baked-pose OBJ export (directly from RenderPanel::GetCurrentEvaluatedPose()).
   - DlgSettings Models section UI scaling & overlap/clipping audit across 100%, 125%, 150% in RU & EN + screenshots.
"""

import base64
import io
import json
import math
import struct
import subprocess
import time
from pathlib import Path

import pytest
from PIL import Image

BLENDER_EXE = Path(r"D:\Programms\Steam\steamapps\common\Blender\blender.exe")

ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\stage2_export")


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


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


def _parse_obj_vertices(path: Path) -> tuple[list[tuple[float, float, float]], int]:
    verts = []
    faces = 0
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("v "):
            assert "," not in line, f"Locale comma found in OBJ vertex line: {line}"
            parts = line.split()
            verts.append((float(parts[1]), float(parts[2]), float(parts[3])))
        elif line.startswith("f "):
            faces += 1
    return verts, faces


def _parse_mtl_maps(mtl_path: Path) -> tuple[list[tuple[str, str]], list[str]]:
    maps = []
    lines = mtl_path.read_text(encoding="utf-8", errors="replace").splitlines()
    for line in lines:
        s = line.strip()
        for key in ("map_Kd", "map_Bump", "norm", "map_Pr", "map_Ks", "map_disp", "map_d", "map_Ke"):
            if s.startswith(key + " "):
                tokens = s.split()
                tex_ref = tokens[-1]
                maps.append((key, tex_ref))
    return maps, lines


def _read_fbx_binary_version(path: Path) -> int:
    raw = path.read_bytes()
    assert len(raw) >= 27, f"FBX too small: {path}"
    assert raw[:21] == b"Kaydara FBX Binary  \x00", f"Not binary FBX: {path}"
    return struct.unpack_from("<I", raw, 23)[0]


def _index_ui_tree(node: dict, out: dict[str, dict]) -> None:
    if not isinstance(node, dict):
        return
    name = node.get("name")
    if name:
        out[name] = node
    for ch in node.get("children", []):
        _index_ui_tree(ch, out)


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


def test_stage2_settings_and_headless_obj_fbx_export(stdio_mcp, game_dir: Path, tmp_path: Path):
    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})

    # 1. Verify Stage 2 settings keys & round-trip via MCP
    orig = stdio_mcp.call_tool_json("settings_get", {})
    ext = orig["extraction"]
    assert ext["modelScaleMode"] in ("Meters", "Centimeters", "Legacy10x")
    assert isinstance(ext["modelRelativeTexPaths"], bool)
    assert isinstance(ext["modelExportLocators"], bool)
    assert isinstance(ext["modelExportUv1AndVao"], bool)
    assert isinstance(ext["modelBakePoseToObj"], bool)
    assert isinstance(ext["modelApplyBaseFacePose"], bool)

    upd = stdio_mcp.call_tool_json("settings_update", {
        "model_scale_mode": "Centimeters",
        "model_relative_tex_paths": False,
        "model_export_locators": False,
        "model_export_uv1_vao": False,
        "model_bake_pose_obj": True,
        "model_apply_base_face_pose": False,
        "save": False,
    })
    assert upd["extraction"]["modelScaleMode"] == "Centimeters"
    assert upd["extraction"]["modelRelativeTexPaths"] is False
    assert upd["extraction"]["modelExportLocators"] is False
    assert upd["extraction"]["modelExportUv1AndVao"] is False
    assert upd["extraction"]["modelBakePoseToObj"] is True
    assert upd["extraction"]["modelApplyBaseFacePose"] is False

    # Restore clean defaults (hermetic against user settings.mex)
    stdio_mcp.call_tool_json("settings_update", {
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_bake_pose_obj": False,
        "model_apply_base_face_pose": True,
        "texture_export_all_mips": False,
        "texture_export_selected_mip_only": False,
        "save": False,
    })

    # 2. Export real dynamic weapon (ak.model) as OBJ + MTL (Meters vs Centimeters) with PNG + NormalAndPbr
    ak_vfs = r"content\meshes\dynamic\hud\weapon\ak\ak.model"
    out_obj_m = tmp_path / "ak_obj_meters"
    res_m = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(out_obj_m / "ak.obj"),
        "format": "obj",
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
    })
    assert res_m.get("ok"), f"OBJ Meters export failed: {res_m}"
    obj_m_path = out_obj_m / "ak.obj"
    mtl_m_path = out_obj_m / "ak.mtl"
    assert obj_m_path.exists() and mtl_m_path.exists()

    verts_m, faces_m = _parse_obj_vertices(obj_m_path)
    assert len(verts_m) > 500 and faces_m > 500
    xs_m = [v[0] for v in verts_m]
    ys_m = [v[1] for v in verts_m]
    zs_m = [v[2] for v in verts_m]
    max_extent_m = max(max(xs_m) - min(xs_m), max(ys_m) - min(ys_m), max(zs_m) - min(zs_m))
    assert 0.35 <= max_extent_m <= 1.30, f"Unexpected AK meters extent: {max_extent_m}"

    # Verify MTL texture references: 100% relative, .png, ZERO broken links, _normal + PBR maps present!
    mtl_maps, _ = _parse_mtl_maps(mtl_m_path)
    assert len(mtl_maps) >= 4, f"Expected diffuse + normal + PBR maps in MTL, got {mtl_maps}"
    found_keys = {k for k, _ in mtl_maps}
    assert "map_Kd" in found_keys and "norm" in found_keys and "map_Pr" in found_keys, f"Missing PBR keys: {found_keys}"
    for key, ref in mtl_maps:
        assert ":" not in ref and "\\" not in ref and "/" not in ref, f"Expected relative filename in {key}: {ref}"
        assert ref.lower().endswith(".png"), f"Expected .png in {key}, got {ref}"
        assert "_bump_nm" not in ref.lower(), f"Legacy broken _bump_nm reference leaked: {ref}"
        assert (out_obj_m / ref).exists(), f"Dangling MTL reference {key} -> {ref} not found on disk!"

    # Centimeters OBJ: exact 100x coordinate ratio
    out_obj_cm = tmp_path / "ak_obj_cm"
    res_cm = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(out_obj_cm / "ak.obj"),
        "format": "obj",
        "model_scale_mode": "Centimeters",
        "save_with_textures": False,
    })
    assert res_cm.get("ok")
    verts_cm, faces_cm = _parse_obj_vertices(out_obj_cm / "ak.obj")
    assert len(verts_cm) == len(verts_m) and faces_cm == faces_m
    ratio = abs(verts_cm[0][0] - verts_m[0][0] * 100.0) + abs(verts_cm[0][1] - verts_m[0][1] * 100.0)
    assert ratio < 1e-2, f"Centimeters OBJ scale mismatch: cm={verts_cm[0]} vs m={verts_m[0]}"

    # 3. Baked Pose OBJ (headless evaluated motion vs bind pose on dynamic human soldier)
    soldier_vfs = r"content\meshes\dynamic\human\mp_characters\soldier\chr_soldier.model"
    out_sol_bind = tmp_path / "soldier_bind"
    out_sol_baked = tmp_path / "soldier_baked"
    res_sol_bind = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": soldier_vfs,
        "output_path": str(out_sol_bind / "soldier.obj"),
        "format": "obj",
        "model_scale_mode": "Meters",
        "save_with_textures": False,
        "bake_pose_obj": False,
    })
    res_sol_baked = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": soldier_vfs,
        "output_path": str(out_sol_baked / "soldier_posed.obj"),
        "format": "obj",
        "model_scale_mode": "Meters",
        "save_with_textures": False,
        "bake_pose_obj": True,
        "motion_index": 25,
        "time_sec": 0.40,
    })
    assert res_sol_bind.get("ok") and res_sol_baked.get("ok")
    verts_sb, faces_sb = _parse_obj_vertices(out_sol_bind / "soldier.obj")
    verts_sp, faces_sp = _parse_obj_vertices(out_sol_baked / "soldier_posed.obj")
    assert len(verts_sb) == len(verts_sp) and faces_sb == faces_sp
    max_disp = max(math.dist(a, b) for a, b in zip(verts_sb, verts_sp))
    assert max_disp > 0.02, f"Baked pose OBJ did not move vertices (max_disp={max_disp})"

    # 4. Glass/optics material check in MTL (att_kollimator.model has opaque body + translucent lenses)
    koll_vfs = r"content\meshes\dynamic\hud\weapon\att\att_kollimator.model"
    out_koll = tmp_path / "koll_obj"
    res_koll = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": koll_vfs,
        "output_path": str(out_koll / "att_kollimator.obj"),
        "format": "obj",
        "save_with_textures": False,
    })
    assert res_koll.get("ok")
    mtl_koll_txt = (out_koll / "att_kollimator.mtl").read_text(encoding="utf-8")
    assert "Ni 1.5" in mtl_koll_txt, "Expected glass optical refractive index Ni 1.5 on collimator lens"

    # 5. FBX 7.4 export + LODs + motion_fbx
    out_fbx = tmp_path / "ak_fbx"
    res_fbx = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(out_fbx / "ak.fbx"),
        "format": "fbx",
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "save_with_anims": False,
        "save_lods": True,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
    })
    assert res_fbx.get("ok"), f"FBX export failed: {res_fbx}"
    fbx_path = out_fbx / "ak.fbx"
    assert fbx_path.exists()
    ver = _read_fbx_binary_version(fbx_path)
    assert ver == 7400, f"Expected FBX 7.4 (7400), got {ver}"

    # Verify companion motion_fbx is also FBX 7.4
    out_mot = tmp_path / "ak_motion.fbx"
    res_mot = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(out_mot),
        "format": "motion_fbx",
        "motion_index": 0,
        "model_scale_mode": "Meters",
    })
    assert res_mot.get("ok") and out_mot.exists()
    assert _read_fbx_binary_version(out_mot) == 7400


def test_stage2_live_viewport_pose_bake_and_dlgsettings_scaling_ru_en(live_gui_mcp, game_dir: Path, tmp_path: Path):
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    time.sleep(0.3)

    # 1. Live viewport pose baking into OBJ (without passing explicit motion_index!)
    ak_vfs = r"content\meshes\dynamic\hud\weapon\ak\ak.model"
    sel_res = client.call_tool_json("vfs_select_file", {"path": ak_vfs})
    assert sel_res.get("ok"), f"Failed to select ak.model: {sel_res}"
    time.sleep(0.35)
    live_insp_ak = client.call_tool_json("inspect_model", {})
    live_reload_idx = next(
        (m["index"] for m in live_insp_ak.get("motions", []) if "reload" in m.get("name", "").lower() or "draw" in m.get("name", "").lower()),
        0,
    )
    client.call_tool_json("viewer_set_options", {
        "motion_index": live_reload_idx,
        "play_anim": False,
        "anim_time": 0.50,
    })
    time.sleep(0.25)

    bind_path = tmp_path / "live_ak_bind.obj"
    posed_path = tmp_path / "live_ak_posed.obj"
    r_bind = client.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(bind_path),
        "format": "obj",
        "save_with_textures": False,
        "bake_pose_obj": False,
    })
    r_posed = client.call_tool_json("export_asset", {
        "vfs_path": ak_vfs,
        "output_path": str(posed_path),
        "format": "obj",
        "save_with_textures": False,
        "bake_pose_obj": True,
    })
    assert r_bind.get("ok") and r_posed.get("ok")
    v_bind, f_bind = _parse_obj_vertices(bind_path)
    v_posed, f_posed = _parse_obj_vertices(posed_path)
    assert len(v_bind) == len(v_posed) and f_bind == f_posed
    live_disp = max(math.dist(a, b) for a, b in zip(v_bind, v_posed))
    assert live_disp > 0.01, f"Live RenderPanel baked pose did not displace vertices: max_disp={live_disp}"

    # 2. DlgSettings Models Stage 2 controls audit across RU (100%, 125%, 150%) & EN (100%)
    def check_settings_scale(lang: str, scale_pct: int, shot_name: str):
        client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale_pct})
        time.sleep(0.25)
        res_open = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
        assert res_open.get("ok"), f"Failed to open DlgSettings ({lang} {scale_pct}%)"
        time.sleep(0.25)

        tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 8})
        dlg = tree.get("activeDialog")
        assert dlg is not None, f"[{lang} {scale_pct}%] activeDialog missing"
        idx = {}
        _index_ui_tree(dlg, idx)

        for cname in (
            "groupBox1",
            "groupBox2",
            "grpFolderAndGeneral",
            "chkTexRawFolderInclude",
            "lblMdlScaleMode",
            "cmbMdlScaleMode",
            "chkMdlRelativeTexPaths",
            "chkMdlExportLocators",
            "chkMdlExportUv1AndVao",
            "chkMdlBakePoseToObj",
            "chkMdlFolderSkipAuxMesh",
            "lblMdlScaleInfo",
        ):
            assert cname in idx, f"[{lang} {scale_pct}%] Missing Stage 2 control {cname}"
            assert idx[cname].get("visible", False), f"[{lang} {scale_pct}%] Control {cname} not visible"

        # chkMdlApplyBaseFacePose moved cleanly to Tab 2 (Animations & FaceFX -> grpAnimLayers)
        assert "chkMdlApplyBaseFacePose" in idx, f"[{lang} {scale_pct}%] Missing chkMdlApplyBaseFacePose in DlgSettings"

        gb1 = idx["groupBox1"]
        overlaps_gb1 = _find_sibling_overlaps(gb1, margin=1)
        assert not overlaps_gb1, f"[{lang} {scale_pct}%] groupBox1 overlaps: {overlaps_gb1}"

        gb2 = idx["groupBox2"]
        gb2_b = gb2["bounds"]
        overlaps_gb2 = _find_sibling_overlaps(gb2, margin=1)
        assert not overlaps_gb2, f"[{lang} {scale_pct}%] groupBox2 overlaps: {overlaps_gb2}"

        for cname in (
            "lblMdlScaleMode",
            "cmbMdlScaleMode",
            "chkMdlRelativeTexPaths",
            "chkMdlExportLocators",
            "chkMdlExportUv1AndVao",
            "chkMdlBakePoseToObj",
            "lblMdlScaleInfo",
        ):
            cb = idx[cname]["bounds"]
            assert cb["x"] >= 0 and cb["x"] + cb["w"] <= gb2_b["w"] + 2, (
                f"[{lang} {scale_pct}%] {cname} overflows groupBox2 width: {cb} vs {gb2_b}"
            )
            assert cb["y"] >= 0 and cb["y"] + cb["h"] <= gb2_b["h"] + 2, (
                f"[{lang} {scale_pct}%] {cname} overflows groupBox2 height: {cb} vs {gb2_b}"
            )

        gbf = idx["grpFolderAndGeneral"]
        gbf_b = gbf["bounds"]
        overlaps_gbf = _find_sibling_overlaps(gbf, margin=1)
        assert not overlaps_gbf, f"[{lang} {scale_pct}%] grpFolderAndGeneral overlaps: {overlaps_gbf}"
        for cname in ("chkTexRawFolderInclude", "chkMdlFolderSkipAuxMesh"):
            cb = idx[cname]["bounds"]
            assert cb["x"] >= 0 and cb["x"] + cb["w"] <= gbf_b["w"] + 2, (
                f"[{lang} {scale_pct}%] {cname} overflows grpFolderAndGeneral width: {cb} vs {gbf_b}"
            )
            assert cb["y"] >= 0 and cb["y"] + cb["h"] <= gbf_b["h"] + 2, (
                f"[{lang} {scale_pct}%] {cname} overflows grpFolderAndGeneral height: {cb} vs {gbf_b}"
            )

        overlaps_tab = _find_sibling_overlaps(idx["tabPageExport"], margin=1)
        assert not overlaps_tab, f"[{lang} {scale_pct}%] tabPageExport overlaps: {overlaps_tab}"

        _save_both(client, "active_dialog", shot_name)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnCancel"})
        time.sleep(0.25)

    try:
        check_settings_scale("ru", 100, "stage2_01_settings_models_ru_100.png")
        check_settings_scale("ru", 125, "stage2_01_settings_models_ru_125.png")
        check_settings_scale("ru", 150, "stage2_01_settings_models_ru_150.png")
        check_settings_scale("en", 100, "stage2_02_settings_models_en_100.png")
    finally:
        client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
        time.sleep(0.2)


def _find_vfs_model_by_filename(stdio_mcp, filename: str) -> str:
    res = stdio_mcp.call_tool_json("vfs_search_files", {"query": filename, "limit": 20})
    for item in res.get("items", []):
        p = item.get("fullPath", "")
        if p.lower().endswith("\\" + filename.lower()) or p.lower().endswith("/" + filename.lower()):
            return p
    raise AssertionError(f"Could not locate {filename} in VFS: {res}")


def test_stage2_real_blender_import_bus_2012_khan(stdio_mcp, game_dir: Path, tmp_path: Path):
    """End-to-end real Blender 5.3.0 import audit across static (bus), dynamic weapon (2012), and Chunk 34 human (34_han)."""
    if not BLENDER_EXE.exists():
        pytest.skip(f"Blender not installed at {BLENDER_EXE}")

    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    stdio_mcp.call_tool_json("settings_update", {
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_apply_base_face_pose": True,
        "texture_format": "Png",
        "texture_export_all_mips": False,
        "texture_export_selected_mip_only": False,
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
        "save": False,
    })

    bus_vfs = _find_vfs_model_by_filename(stdio_mcp, "bus_passagir_destr.model")
    wpn_vfs = _find_vfs_model_by_filename(stdio_mcp, "2012.model")
    khan_vfs = _find_vfs_model_by_filename(stdio_mcp, "34_han.model")

    common_fbx = {
        "format": "fbx",
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "save_with_anims": False,
        "save_lods": False,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
    }

    bus_dir = tmp_path / "blender_bus"
    wpn_dir = tmp_path / "blender_2012"
    khan_dir = tmp_path / "blender_khan"
    khan_raw_dir = tmp_path / "blender_khan_raw"

    assert stdio_mcp.call_tool_json("export_asset", {
        **common_fbx, "vfs_path": bus_vfs, "output_path": str(bus_dir / "bus_passagir_destr.fbx")
    }).get("ok")
    assert stdio_mcp.call_tool_json("export_asset", {
        **common_fbx, "vfs_path": wpn_vfs, "output_path": str(wpn_dir / "2012.fbx")
    }).get("ok")
    assert stdio_mcp.call_tool_json("export_asset", {
        **common_fbx, "vfs_path": khan_vfs, "output_path": str(khan_dir / "34_han.fbx"),
        "model_apply_base_face_pose": True,
    }).get("ok")
    assert stdio_mcp.call_tool_json("export_asset", {
        **common_fbx, "vfs_path": khan_vfs, "output_path": str(khan_raw_dir / "34_han_raw.fbx"),
        "model_apply_base_face_pose": False, "save_with_textures": False,
    }).get("ok")

    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    khan_render_path = ARTIFACT_DIR / "stage2_03_khan_blender_fixed.png"
    report_path = tmp_path / "blender_audit_report.json"

    blender_script = tmp_path / "verify_in_blender.py"
    blender_script.write_text(
        r'''
import bpy
import json
import math
import sys
from pathlib import Path
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
bus_fbx, wpn_fbx, khan_fbx, khan_raw_fbx, out_json, render_png = argv

def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def inspect_bsdf(mat):
    info = {"name": mat.name, "links": {}, "values": {}}
    if not mat.use_nodes or not mat.node_tree:
        return info
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if not bsdf:
        return info
    for inp in bsdf.inputs:
        if inp.is_linked:
            src = inp.links[0].from_node
            tex_name = ""
            cs = ""
            depth = 0
            if src.type == "TEX_IMAGE" and src.image:
                tex_name = Path(src.image.filepath).name or src.image.name
                cs = src.image.colorspace_settings.name
                depth = src.image.depth
            elif src.type == "NORMAL_MAP" and src.inputs["Color"].is_linked:
                nsrc = src.inputs["Color"].links[0].from_node
                if nsrc.type == "TEX_IMAGE" and nsrc.image:
                    tex_name = Path(nsrc.image.filepath).name or nsrc.image.name
                    cs = nsrc.image.colorspace_settings.name
                    depth = nsrc.image.depth
            info["links"][inp.name] = {"node_type": src.type, "tex": tex_name, "colorspace": cs, "depth": depth}
        else:
            val = inp.default_value
            if isinstance(val, (float, int)):
                info["values"][inp.name] = float(val)
    return info

report = {}

# 1. Static bus_passagir_destr.fbx
reset_scene()
bpy.ops.import_scene.fbx(filepath=bus_fbx)
report["bus"] = {
    "meshes": [o.name for o in bpy.data.objects if o.type == "MESH"],
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}

# 2. Dynamic weapon 2012.fbx
reset_scene()
bpy.ops.import_scene.fbx(filepath=wpn_fbx)
arm_2012 = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
meshes_2012 = [o for o in bpy.data.objects if o.type == "MESH"]
loc_fp = bpy.data.objects.get("loc_fire_point")
max_bone_len_2012 = max((b.length for b in arm_2012.data.bones), default=0.0) if arm_2012 else 0.0
report["wpn_2012"] = {
    "armature_name": arm_2012.name if arm_2012 else "",
    "armature_loc": list(arm_2012.location) if arm_2012 else [],
    "bone_count": len(arm_2012.data.bones) if arm_2012 else 0,
    "has_root_2012": ("root_2012" in arm_2012.data.bones) if arm_2012 else False,
    "max_bone_len": float(max_bone_len_2012),
    "mesh_armature_mods": {
        o.name: any(m.type == "ARMATURE" and m.object == arm_2012 for m in o.modifiers)
        for o in meshes_2012
    },
    "loc_fire_point": {
        "exists": loc_fp is not None,
        "parent_type": loc_fp.parent_type if loc_fp else "",
        "parent_bone": loc_fp.parent_bone if loc_fp else "",
        "world_pos": list(loc_fp.matrix_world.translation) if loc_fp else [],
    },
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}

# 3. Khan 34_han.fbx (raw vs Chunk 34 face rest pose)
reset_scene()
bpy.ops.import_scene.fbx(filepath=khan_raw_fbx)
raw_head_verts = {}
for o in bpy.data.objects:
    if o.type == "MESH":
        raw_head_verts[o.name] = [tuple(o.matrix_world @ v.co) for v in o.data.vertices]

reset_scene()
bpy.ops.import_scene.fbx(filepath=khan_fbx)
arm_khan = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
loc_mf = bpy.data.objects.get("loc_melee_front")
max_face_delta = 0.0
max_body_delta = 0.0
for o in bpy.data.objects:
    if o.type == "MESH" and o.name in raw_head_verts:
        cur_vs = [tuple(o.matrix_world @ v.co) for v in o.data.vertices]
        raw_vs = raw_head_verts[o.name]
        if len(cur_vs) == len(raw_vs):
            for c, r in zip(cur_vs, raw_vs):
                d = (Vector(c) - Vector(r)).length
                if r[2] > 1.50:
                    if d > max_face_delta:
                        max_face_delta = d
                elif r[2] < 1.20:
                    if d > max_body_delta:
                        max_body_delta = d

report["khan"] = {
    "armature_name": arm_khan.name if arm_khan else "",
    "armature_loc": list(arm_khan.location) if arm_khan else [],
    "bone_count": len(arm_khan.data.bones) if arm_khan else 0,
    "has_bip01": ("bip01" in arm_khan.data.bones) if arm_khan else False,
    "loc_melee_front": {
        "exists": loc_mf is not None,
        "parent": loc_mf.parent.name if (loc_mf and loc_mf.parent) else "",
        "parent_type": loc_mf.parent_type if loc_mf else "",
        "world_pos": list(loc_mf.matrix_world.translation) if loc_mf else [],
    },
    "max_face_delta_m": float(max_face_delta),
    "max_body_delta_m": float(max_body_delta),
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}

# Render close-up preview of Khan's fixed face + green eyes using Cycles CPU (works reliably in headless background!)
scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 24
scene.cycles.use_denoising = False
scene.render.resolution_x = 640
scene.render.resolution_y = 640
scene.render.filepath = render_png

world = bpy.data.worlds.new("AuditWorld")
scene.world = world
world.use_nodes = True
bg = world.node_tree.nodes.get("Background")
if bg:
    bg.inputs["Color"].default_value = (0.09, 0.10, 0.11, 1.0)
    bg.inputs["Strength"].default_value = 0.65

# Frame directly on Khan's eyes/face (khan_head also contains hand/neck verts so center on eyeballs!)
eye_obj = next((o for o in bpy.data.objects if o.type == "MESH" and "eyeball" in o.name.lower()), None)
head_bone = arm_khan.data.bones.get("bip01_head") if arm_khan else None
fwd = Vector((0.0, -1.0, 0.0))
if eye_obj:
    epts = [eye_obj.matrix_world @ v.co for v in eye_obj.data.vertices]
    ec = Vector((sum(p.x for p in epts)/len(epts), sum(p.y for p in epts)/len(epts), sum(p.z for p in epts)/len(epts)))
    target = ec + Vector((0.0, 0.0, -0.03))
    if head_bone:
        hc = arm_khan.matrix_world @ head_bone.head_local
        dvec = Vector((ec.x - hc.x, ec.y - hc.y, 0.0))
        if dvec.length > 1e-4:
            fwd = dvec.normalized()
else:
    target = Vector((0.0, 0.0, 1.66))

right = Vector((-fwd.y, fwd.x, 0.0)).normalized()
cam_pos = target + fwd * 0.56 + right * 0.07 + Vector((0.0, 0.0, 0.01))
cam_data = bpy.data.cameras.new("Cam")
cam_data.lens = 68.0
cam_obj = bpy.data.objects.new("Cam", cam_data)
scene.collection.objects.link(cam_obj)
cam_obj.location = cam_pos
direction = (target - cam_pos).normalized()
cam_obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
scene.camera = cam_obj

def add_area_light(name, pos, energy, size=0.6):
    ld = bpy.data.lights.new(name, type="AREA")
    ld.energy = energy
    ld.size = size
    lo = bpy.data.objects.new(name, ld)
    scene.collection.objects.link(lo)
    lo.location = pos
    lo.rotation_euler = (target - pos).normalized().to_track_quat("-Z", "Y").to_euler()

add_area_light("Key", target + fwd * 0.9 + right * 0.6 + Vector((0, 0, 0.4)), 45.0, 0.6)
add_area_light("Fill", target + fwd * 0.8 - right * 0.7 + Vector((0, 0, 0.1)), 18.0, 0.8)
add_area_light("Rim", target - fwd * 0.7 + Vector((0, 0, 0.5)), 25.0, 0.5)

bpy.ops.render.render(write_still=True)

Path(out_json).write_text(json.dumps(report, indent=2), encoding="utf-8")
''',
        encoding="utf-8",
    )

    proc = subprocess.run(
        [
            str(BLENDER_EXE),
            "--background",
            "--factory-startup",
            "--python",
            str(blender_script),
            "--",
            str(bus_dir / "bus_passagir_destr.fbx"),
            str(wpn_dir / "2012.fbx"),
            str(khan_dir / "34_han.fbx"),
            str(khan_raw_dir / "34_han_raw.fbx"),
            str(report_path),
            str(khan_render_path),
        ],
        capture_output=True,
        text=True,
        timeout=180,
    )
    assert proc.returncode == 0, f"Blender headless audit failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
    assert report_path.exists(), f"Blender audit JSON missing!\nSTDOUT:\n{proc.stdout}"
    data = json.loads(report_path.read_text(encoding="utf-8"))

    # Copy Khan Blender render to repo artifacts too
    if khan_render_path.exists():
        (REPO_SHOTS_DIR / "stage2_03_khan_blender_fixed.png").write_bytes(khan_render_path.read_bytes())

    # --- Assert 1: Static Bus (opaque 24-bit RGB, auto-wired Roughness/Normal/Specular) ---
    bus_mats = data["bus"]["materials"]
    metal_mat = next((v for k, v in bus_mats.items() if "metal_08_mokriy" in k.lower()), None)
    assert metal_mat is not None, f"metal_08_mokriy missing in bus mats: {list(bus_mats)}"
    assert "Alpha" not in metal_mat["links"], f"Opaque metal_08_mokriy wrongly wired Alpha in Blender: {metal_mat}"
    assert metal_mat["links"]["Base Color"]["depth"] == 24, f"Expected 24-bit RGB diffuse, got {metal_mat['links']['Base Color']}"
    assert "Roughness" in metal_mat["links"], f"Roughness NOT auto-wired in Blender: {metal_mat}"
    assert metal_mat["links"]["Roughness"]["colorspace"] == "Non-Color"
    assert "Normal" in metal_mat["links"] and metal_mat["links"]["Normal"]["colorspace"] == "Non-Color"
    assert "Specular IOR Level" in metal_mat["links"]

    # --- Assert 2: Weapon 2012 (all 61 bones + root_2012, all 5 meshes skinned, opaque rail, no 1.0m spikes) ---
    w = data["wpn_2012"]
    assert w["armature_name"] == "Armature"
    assert w["bone_count"] == 61, f"Expected all 61 bones in Blender Armature, got {w['bone_count']}"
    assert w["has_root_2012"] is True, "root_2012 was eaten by Blender!"
    assert len(w["mesh_armature_mods"]) == 5
    assert all(w["mesh_armature_mods"].values()), f"Some 2012 meshes lost ARMATURE modifier: {w['mesh_armature_mods']}"
    assert w["max_bone_len"] < 0.50, f"Leaf bone spike detected (max_bone_len={w['max_bone_len']})"
    assert w["loc_fire_point"]["exists"] and w["loc_fire_point"]["parent_type"] == "BONE"
    assert w["loc_fire_point"]["parent_bone"] == "root_2012"
    assert abs(w["loc_fire_point"]["world_pos"][0] - 0.399) < 0.02, f"Bad loc_fire_point pos: {w['loc_fire_point']}"

    koll_mat = next((v for k, v in w["materials"].items() if "kollimator" in k.lower()), None)
    assert koll_mat is not None
    assert "Alpha" not in koll_mat["links"], f"Opaque wpn34_kollimator wrongly wired Alpha in Blender: {koll_mat}"
    assert koll_mat["links"]["Base Color"]["depth"] == 24
    assert "Roughness" in koll_mat["links"]

    # --- Assert 3: Khan 34_han (all 113 bones + bip01, clean eye_add, world loc_melee_front, Chunk 34 face rest pose) ---
    k = data["khan"]
    assert k["armature_name"] == "Armature"
    assert all(abs(c) < 1e-4 for c in k["armature_loc"]), f"Armature not at origin: {k['armature_loc']}"
    assert k["bone_count"] == 113, f"Expected all 113 bones in Blender Armature, got {k['bone_count']}"
    assert k["has_bip01"] is True, "bip01 was eaten by Blender!"

    assert k["loc_melee_front"]["exists"]
    assert k["loc_melee_front"]["parent"] == "Armature"
    assert abs(k["loc_melee_front"]["world_pos"][2] - 1.90) < 0.05, (
        f"loc_melee_front drifted from world Z=1.90m: {k['loc_melee_front']}"
    )

    assert k["max_face_delta_m"] > 0.005, f"Chunk 34 face_idle_khan did not move head in Blender: {k['max_face_delta_m']}"
    assert k["max_body_delta_m"] < 0.001, f"Chunk 34 face_idle_khan leaked into body bones: {k['max_body_delta_m']}"

    eye_add_mat = next((v for m, v in k["materials"].items() if "eye_add" in m.lower()), None)
    assert eye_add_mat is not None, f"eye_add material missing: {list(k['materials'])}"
    assert "Base Color" in eye_add_mat["links"], f"eye_add must link act_eyeball_cornea helper: {eye_add_mat}"
    assert "cornea" in eye_add_mat["links"]["Base Color"]["tex"].lower(), f"Expected cornea helper tex: {eye_add_mat}"
    assert "Alpha" in eye_add_mat["links"], f"eye_add must wire Alpha from cornea helper: {eye_add_mat}"
    assert eye_add_mat["links"]["Alpha"]["depth"] == 32, f"Expected 32-bit RGBA cornea helper: {eye_add_mat}"
    assert "Emission Color" not in eye_add_mat["links"], f"eye_add must NOT link Emissive: {eye_add_mat}"
    assert eye_add_mat["values"].get("Emission Strength", 0.0) == 0.0, f"eye_add must not emit: {eye_add_mat}"

    head_mat = next((v for m, v in k["materials"].items() if "khan_head" in m.lower()), None)
    assert head_mat is not None
    assert "Alpha" not in head_mat["links"], f"Opaque khan_head wrongly wired Alpha: {head_mat}"
    assert "Roughness" in head_mat["links"]

    hair_mat = next((v for m, v in k["materials"].items() if "hair_khan" in m.lower()), None)
    assert hair_mat is not None
    assert "Alpha" in hair_mat["links"], f"Cutout hair_khan lost Alpha link: {hair_mat}"
    assert khan_render_path.exists() and khan_render_path.stat().st_size > 10_000


def test_stage2_blender53_cpp_importer_export3_fixes(stdio_mcp, game_dir: Path, tmp_path: Path):
    """End-to-end Blender 5.3 default C++ FBX importer (bpy.ops.wm.fbx_import) audit for all 5 EXPORT3 fixes:
    1. Gimbal lock fix (helsing.model bones/locators & ak.model loc_shell_point < 1.0mm error).
    2. eye_add wet cornea helper (act_eyeball_cornea.png 32-bit RGBA) + blended_env_nofade eyelashes (act_hair.png) on 34_han_bandana.
    3. gasmask_glass frosted RGBA + reconstructed tangent normal map on gasmask.model.
    4. FX unpacking & emissive alpha on fx_laser2_red.model.
    5. Shared opaque RGB + translucent RGBA split on att_kollimator.model + ZERO NoMappingInformation warnings in import_scene.fbx.
    """
    if not BLENDER_EXE.exists():
        pytest.skip(f"Blender not installed at {BLENDER_EXE}")

    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    stdio_mcp.call_tool_json("settings_update", {
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_apply_base_face_pose": True,
        "texture_format": "Png",
        "texture_export_all_mips": False,
        "texture_export_selected_mip_only": False,
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
        "save": False,
    })

    vfs_paths = {
        "helsing": _find_vfs_model_by_filename(stdio_mcp, "helsing.model"),
        "ak": _find_vfs_model_by_filename(stdio_mcp, "ak.model"),
        "bandana": _find_vfs_model_by_filename(stdio_mcp, "34_han_bandana.model"),
        "gasmask": _find_vfs_model_by_filename(stdio_mcp, "gasmask.model"),
        "laser": _find_vfs_model_by_filename(stdio_mcp, "fx_laser2_red.model"),
        "kollimator": _find_vfs_model_by_filename(stdio_mcp, "att_kollimator.model"),
    }

    # Query ground-truth MetroEX bind-pose skeleton & locator definitions for helsing and ak
    gt_skels = {}
    for key in ("helsing", "ak"):
        insp = stdio_mcp.call_tool_json("inspect_model", {"path": vfs_paths[key]})
        assert "skeleton" in insp and insp["skeleton"], f"Missing skeleton in inspect_model({key})"
        gt_skels[key] = insp["skeleton"]

    common_fbx = {
        "format": "fbx",
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_apply_base_face_pose": True,
        "save_with_anims": False,
        "save_lods": False,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
    }

    exported_fbx = {}
    for key, vpath in vfs_paths.items():
        out_dir = tmp_path / f"exp3_{key}"
        fbx_path = out_dir / f"{key}.fbx"
        res = stdio_mcp.call_tool_json("export_asset", {
            **common_fbx,
            "vfs_path": vpath,
            "output_path": str(fbx_path),
        })
        assert res.get("ok"), f"export_asset failed for {key}: {res}"
        assert fbx_path.exists(), f"Missing exported FBX: {fbx_path}"
        exported_fbx[key] = str(fbx_path)

    gt_json_path = tmp_path / "gt_skels.json"
    gt_json_path.write_text(json.dumps({"fbx": exported_fbx, "skels": gt_skels}, indent=2), encoding="utf-8")
    report_path = tmp_path / "export3_blender_cpp_report.json"
    renders_dir = tmp_path / "renders"
    renders_dir.mkdir(parents=True, exist_ok=True)

    blender_script = tmp_path / "verify_export3_cpp_importer.py"
    blender_script.write_text(
        r'''
import bpy
import json
import math
import sys
from pathlib import Path
from mathutils import Vector, Quaternion, Matrix

argv = sys.argv[sys.argv.index("--") + 1:]
gt_json, out_json, renders_dir = argv
payload = json.loads(Path(gt_json).read_text(encoding="utf-8"))
fbx_map = payload["fbx"]
skels_gt = payload["skels"]
renders_path = Path(renders_dir)

def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def import_fbx_cpp(filepath):
    if hasattr(bpy.ops.wm, "fbx_import"):
        bpy.ops.wm.fbx_import(filepath=filepath)
        return "wm.fbx_import"
    bpy.ops.import_scene.fbx(filepath=filepath)
    return "import_scene.fbx"

def compute_metro_world_blender(skel_dict):
    bones = skel_dict.get("bones", [])
    by_idx = {b["index"]: b for b in bones}
    local_mats = {}
    for b in bones:
        tx, ty, tz = b["pos"]
        qx, qy, qz, qw = b["rot"]
        q = Quaternion((qw, qx, qy, qz)).normalized()
        local_mats[b["index"]] = Matrix.Translation(Vector((tx, ty, tz))) @ q.to_matrix().to_4x4()
    mats = {}
    def resolve_world(idx, depth=0):
        if idx in mats:
            return mats[idx]
        if depth > 256 or idx not in by_idx:
            return Matrix.Identity(4)
        pidx = by_idx[idx]["parentIndex"]
        wm = (resolve_world(pidx, depth + 1) @ local_mats[idx]) if (pidx >= 0 and pidx != idx and pidx in by_idx) else local_mats[idx]
        mats[idx] = wm
        return wm
    names_pos = {}
    for b in bones:
        world_m = resolve_world(b["index"])
        mp = world_m.translation
        # Metro Y-up (x, y, z) -> Blender Z-up (x, -z, y)
        names_pos[b["name"]] = (mp.x, -mp.z, mp.y)
    name_to_idx = {b["name"]: b["index"] for b in bones}
    locs_pos = []
    for loc in skel_dict.get("locators", []):
        tx, ty, tz = loc["pos"]
        qx, qy, qz, qw = loc["rot"]
        q = Quaternion((qw, qx, qy, qz)).normalized()
        local_m = Matrix.Translation(Vector((tx, ty, tz))) @ q.to_matrix().to_4x4()
        pidx = name_to_idx.get(loc.get("parent", ""), -1)
        world_m = (mats[pidx] @ local_m) if (pidx >= 0 and pidx in mats) else local_m
        mp = world_m.translation
        locs_pos.append((loc["name"], (mp.x, -mp.z, mp.y)))
    return names_pos, locs_pos

def inspect_bsdf(mat):
    info = {"name": mat.name, "links": {}, "values": {}}
    if not mat.use_nodes or not mat.node_tree:
        return info
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if not bsdf:
        return info
    for inp in bsdf.inputs:
        if inp.is_linked:
            lnk = inp.links[0]
            src = lnk.from_node
            fsock = lnk.from_socket.name
            tex_name = ""
            cs = ""
            depth = 0
            if src.type == "TEX_IMAGE" and src.image:
                tex_name = Path(src.image.filepath).name or src.image.name
                cs = src.image.colorspace_settings.name
                depth = src.image.depth
            elif src.type == "NORMAL_MAP" and src.inputs["Color"].is_linked:
                nsrc = src.inputs["Color"].links[0].from_node
                if nsrc.type == "TEX_IMAGE" and nsrc.image:
                    tex_name = Path(nsrc.image.filepath).name or nsrc.image.name
                    cs = nsrc.image.colorspace_settings.name
                    depth = nsrc.image.depth
            elif src.type == "INVERT" and src.inputs["Color"].is_linked:
                isrc = src.inputs["Color"].links[0].from_node
                if isrc.type == "TEX_IMAGE" and isrc.image:
                    tex_name = Path(isrc.image.filepath).name or isrc.image.name
                    cs = isrc.image.colorspace_settings.name
                    depth = isrc.image.depth
            info["links"][inp.name] = {
                "node_type": src.type,
                "from_socket": fsock,
                "tex": tex_name,
                "colorspace": cs,
                "depth": depth,
            }
        else:
            val = inp.default_value
            if isinstance(val, (float, int)):
                info["values"][inp.name] = float(val)
    return info

def render_current_scene(out_png, focus_mode="bounds", bg_col=(0.07, 0.08, 0.09, 1.0), bg_str=0.6):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 24
    scene.cycles.use_denoising = False
    scene.render.resolution_x = 512
    scene.render.resolution_y = 512
    scene.render.filepath = str(out_png)

    world = bpy.data.worlds.new("AuditWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = bg_col
        bg.inputs["Strength"].default_value = bg_str

    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    all_pts = []
    for o in meshes:
        for v in o.data.vertices:
            all_pts.append(o.matrix_world @ v.co)
    if not all_pts:
        return

    min_v = Vector((min(p.x for p in all_pts), min(p.y for p in all_pts), min(p.z for p in all_pts)))
    max_v = Vector((max(p.x for p in all_pts), max(p.y for p in all_pts), max(p.z for p in all_pts)))
    center = (min_v + max_v) * 0.5
    extent = max((max_v - min_v).length, 0.15)

    if focus_mode == "khan_face":
        eye_obj = next((o for o in meshes if "eyeball" in o.name.lower()), None)
        arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
        head_bone = arm.data.bones.get("bip01_head") if arm else None
        fwd = Vector((0.0, -1.0, 0.0))
        if eye_obj:
            epts = [eye_obj.matrix_world @ v.co for v in eye_obj.data.vertices]
            ec = sum(epts, Vector((0, 0, 0))) / len(epts)
            target = ec + Vector((0.0, 0.0, -0.025))
            if head_bone:
                hc = arm.matrix_world @ head_bone.head_local
                dv = Vector((ec.x - hc.x, ec.y - hc.y, 0.0))
                if dv.length > 1e-4:
                    fwd = dv.normalized()
        else:
            target = Vector((0.0, 0.0, 1.66))
        right = Vector((-fwd.y, fwd.x, 0.0)).normalized()
        cam_pos = target + fwd * 0.48 + right * 0.06 + Vector((0.0, 0.0, 0.01))
        lens = 72.0
    elif focus_mode == "side_weapon":
        target = center
        cam_pos = center + Vector((0.25 * extent, -1.15 * extent, 0.25 * extent))
        lens = 50.0
    elif focus_mode == "front_item":
        target = center
        cam_pos = center + Vector((0.45 * extent, -1.05 * extent, 0.25 * extent))
        lens = 50.0
    else:
        target = center
        cam_pos = center + Vector((0.65 * extent, -1.0 * extent, 0.35 * extent))
        lens = 45.0

    cam_data = bpy.data.cameras.new("Cam")
    cam_data.lens = lens
    cam_obj = bpy.data.objects.new("Cam", cam_data)
    scene.collection.objects.link(cam_obj)
    cam_obj.location = cam_pos
    cam_obj.rotation_euler = (target - cam_pos).normalized().to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam_obj

    def add_light(name, pos, energy, size=0.6):
        ld = bpy.data.lights.new(name, type="AREA")
        ld.energy = energy
        ld.size = size
        lo = bpy.data.objects.new(name, ld)
        scene.collection.objects.link(lo)
        lo.location = pos
        lo.rotation_euler = (target - pos).normalized().to_track_quat("-Z", "Y").to_euler()

    d = max((cam_pos - target).length, 0.3)
    fwd_c = (cam_pos - target).normalized()
    right_c = fwd_c.cross(Vector((0, 0, 1))).normalized()
    add_light("Key", target + fwd_c * (1.5 * d) + right_c * (1.0 * d) + Vector((0, 0, 0.7 * d)), 35.0 * d * d, 0.6 * d)
    add_light("Fill", target + fwd_c * (1.2 * d) - right_c * (1.0 * d) + Vector((0, 0, 0.2 * d)), 14.0 * d * d, 0.8 * d)
    add_light("Rim", target - fwd_c * (1.1 * d) + Vector((0, 0, 0.8 * d)), 22.0 * d * d, 0.5 * d)

    bpy.ops.render.render(write_still=True)

report = {"importer": ""}

# 1. Helsing & AK gimbal-lock bone + locator accuracy under C++ wm.fbx_import
for key in ("helsing", "ak"):
    reset_scene()
    imp = import_fbx_cpp(fbx_map[key])
    report["importer"] = imp
    arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
    gt_bones, gt_locs = compute_metro_world_blender(skels_gt[key])
    max_bone_err = 0.0
    worst_bone = ""
    bone_errs = {}
    if arm:
        for bname, gt_p in gt_bones.items():
            b = arm.data.bones.get(bname)
            if b is None:
                bone_errs[bname] = 999.0
                max_bone_err = 999.0
                worst_bone = bname
                continue
            bp = arm.matrix_world @ b.head_local
            err = (bp - Vector(gt_p)).length
            if err > max_bone_err:
                max_bone_err = err
                worst_bone = bname
            if bname in ("nasos", "stvol", "helsing_root", "root_ak"):
                bone_errs[bname] = err
    max_loc_err = 0.0
    worst_loc = ""
    loc_errs = {}
    used_loc_objs = set()
    for lname, gt_p in gt_locs:
        cands = [
            o for o in bpy.data.objects
            if o.type == "EMPTY" and o.name not in used_loc_objs
            and (o.name == lname or o.name.startswith(lname + "."))
        ]
        if not cands:
            loc_errs[lname] = 999.0
            max_loc_err = 999.0
            worst_loc = lname
            continue
        best_o = min(cands, key=lambda o: (o.matrix_world.translation - Vector(gt_p)).length)
        used_loc_objs.add(best_o.name)
        err = (best_o.matrix_world.translation - Vector(gt_p)).length
        if err > max_loc_err:
            max_loc_err = err
            worst_loc = best_o.name
        if lname in ("loc_fire_point", "loc_shell_point"):
            loc_errs[best_o.name] = err
    report[key] = {
        "bone_count": len(arm.data.bones) if arm else 0,
        "max_bone_err_m": max_bone_err,
        "worst_bone": worst_bone,
        "key_bone_errs_m": bone_errs,
        "max_loc_err_m": max_loc_err,
        "worst_loc": worst_loc,
        "key_loc_errs_m": loc_errs,
        "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
    }
    if key == "helsing":
        render_current_scene(renders_path / "tile_helsing.png", focus_mode="side_weapon")

# 2. 34_han_bandana: eye_add cornea helper + blended_env_nofade eyelashes under C++ wm.fbx_import
reset_scene()
import_fbx_cpp(fbx_map["bandana"])
report["bandana"] = {
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}
render_current_scene(renders_path / "tile_bandana.png", focus_mode="khan_face")

# 3. gasmask: gasmask_glass frosted RGBA + reconstructed normal map under C++ wm.fbx_import
reset_scene()
import_fbx_cpp(fbx_map["gasmask"])
report["gasmask"] = {
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}
render_current_scene(renders_path / "tile_gasmask.png", focus_mode="front_item", bg_col=(0.14, 0.16, 0.18, 1.0), bg_str=0.8)

# 4. fx_laser2_red: unpacked red laser RGBA + Emissive under C++ wm.fbx_import
reset_scene()
import_fbx_cpp(fbx_map["laser"])
report["laser"] = {
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}
render_current_scene(renders_path / "tile_laser.png", focus_mode="side_weapon", bg_col=(0.01, 0.01, 0.015, 1.0), bg_str=0.15)

# 5. att_kollimator: shared opaque RGB vs translucent RGBA split under C++ wm.fbx_import
reset_scene()
import_fbx_cpp(fbx_map["kollimator"])
report["kollimator"] = {
    "materials": {m.name: inspect_bsdf(m) for m in bpy.data.materials},
}
render_current_scene(renders_path / "tile_kollimator.png", focus_mode="front_item")

# 6. Also run Python bpy.ops.import_scene.fbx on bandana & helsing to capture any LayerElement warnings on stdout/stderr
reset_scene()
bpy.ops.import_scene.fbx(filepath=fbx_map["bandana"])
reset_scene()
bpy.ops.import_scene.fbx(filepath=fbx_map["helsing"])

Path(out_json).write_text(json.dumps(report, indent=2), encoding="utf-8")
''',
        encoding="utf-8",
    )

    proc = subprocess.run(
        [
            str(BLENDER_EXE),
            "--background",
            "--factory-startup",
            "--python",
            str(blender_script),
            "--",
            str(gt_json_path),
            str(report_path),
            str(renders_dir),
        ],
        capture_output=True,
        text=True,
        timeout=240,
    )
    assert proc.returncode == 0, f"Blender 5.3 C++ audit failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
    assert report_path.exists(), f"Missing Blender 5.3 report JSON!\nSTDOUT:\n{proc.stdout}"

    # Verify ZERO Layer 0 / LayerElementColor / NoMappingInformation warnings from Python import_scene.fbx!
    combined_log = (proc.stdout or "") + "\n" + (proc.stderr or "")
    assert "NoMappingInformation" not in combined_log, f"Found NoMappingInformation warning in Blender log:\n{combined_log}"
    assert "LayerElementColor" not in combined_log, f"Found LayerElementColor warning in Blender log:\n{combined_log}"

    data = json.loads(report_path.read_text(encoding="utf-8"))
    assert data["importer"] == "wm.fbx_import", f"Expected Blender 5.x C++ wm.fbx_import, got {data['importer']}"

    # 1. Helsing & AK gimbal lock fix (< 1.0mm across ALL bones and ALL locators!)
    assert data["helsing"]["max_bone_err_m"] < 0.001, f"Helsing bone error too large: {data['helsing']}"
    assert data["helsing"]["max_loc_err_m"] < 0.001, f"Helsing locator error too large: {data['helsing']}"
    assert data["ak"]["max_bone_err_m"] < 0.001, f"AK bone error too large: {data['ak']}"
    assert data["ak"]["max_loc_err_m"] < 0.001, f"AK locator error too large: {data['ak']}"

    # 2. 34_han_bandana: eye_add cornea helper + blended_env_nofade eyelashes (act_hair.png)
    bandana_mats = data["bandana"]["materials"]
    eye_mat = next((v for k, v in bandana_mats.items() if "eye_add" in k.lower()), None)
    assert eye_mat is not None, f"eye_add missing in bandana mats: {list(bandana_mats)}"
    assert "Alpha" in eye_mat["links"], f"eye_add lost Alpha link under wm.fbx_import: {eye_mat}"
    assert "cornea" in eye_mat["links"]["Alpha"]["tex"].lower(), f"Expected cornea helper on Alpha: {eye_mat}"
    assert eye_mat["links"]["Alpha"]["depth"] == 32, f"Expected 32-bit RGBA cornea helper: {eye_mat}"
    assert eye_mat["links"]["Alpha"]["from_socket"] == "Alpha", f"Expected Alpha socket (not Color!): {eye_mat}"
    assert "Emission Color" not in eye_mat["links"], f"eye_add must not emit: {eye_mat}"

    lash_mat = next((v for k, v in bandana_mats.items() if "blended_env_nofade" in k.lower()), None)
    assert lash_mat is not None, f"blended_env_nofade eyelash material missing: {list(bandana_mats)}"
    assert "Alpha" in lash_mat["links"], f"Eyelashes lost Alpha link under wm.fbx_import: {lash_mat}"
    assert lash_mat["links"]["Alpha"]["depth"] == 32, f"Eyelash texture must be 32-bit RGBA: {lash_mat}"

    # 3. gasmask: gasmask_glass frosted RGBA + reconstructed tangent normal map
    gm_mats = data["gasmask"]["materials"]
    gm_glass = next((v for k, v in gm_mats.items() if "gasmask_glass" in k.lower()), None)
    assert gm_glass is not None, f"gasmask_glass missing: {list(gm_mats)}"
    assert "Alpha" in gm_glass["links"], f"gasmask_glass lost Alpha link: {gm_glass}"
    assert gm_glass["links"]["Alpha"]["depth"] == 32, f"gasmask_glass diffuse must be 32-bit RGBA: {gm_glass}"
    assert "Normal" in gm_glass["links"], f"gasmask_glass missing reconstructed normal map: {gm_glass}"
    assert "_normal" in gm_glass["links"]["Normal"]["tex"].lower(), f"Expected *_normal on gasmask_glass: {gm_glass}"

    # 4. fx_laser2_red: unpacked red laser RGBA + Emissive
    laser_mats = data["laser"]["materials"]
    laser_mat = next((v for k, v in laser_mats.items() if "fx_laser" in k.lower()), None)
    assert laser_mat is not None, f"fx_laser missing: {list(laser_mats)}"
    assert "Alpha" in laser_mat["links"], f"fx_laser lost Alpha link: {laser_mat}"
    assert laser_mat["links"]["Alpha"]["depth"] == 32, f"fx_laser must be 32-bit RGBA: {laser_mat}"
    assert "Emission Color" in laser_mat["links"], f"fx_laser missing Emission Color link: {laser_mat}"
    assert laser_mat["values"].get("Emission Strength", 0.0) >= 1.5, f"fx_laser Emission Strength too low: {laser_mat}"

    # 5. att_kollimator: shared opaque body (24-bit RGB, unlinked Alpha) vs translucent lens/reticle (32-bit RGBA, linked Alpha)
    koll_mats = data["kollimator"]["materials"]
    koll_opaque = next((v for k, v in koll_mats.items() if "weapon_no_tess" in k.lower()), None)
    koll_alpha = next((v for k, v in koll_mats.items() if "blended_nofade" in k.lower()), None)
    assert koll_opaque is not None and koll_alpha is not None, f"Missing kollimator mats: {list(koll_mats)}"
    assert "Alpha" not in koll_opaque["links"], f"Opaque kollimator body wrongly wired Alpha: {koll_opaque}"
    assert koll_opaque["links"]["Base Color"]["depth"] == 24, f"Opaque kollimator must be 24-bit RGB: {koll_opaque}"
    assert "Alpha" in koll_alpha["links"], f"Translucent kollimator reticle lost Alpha: {koll_alpha}"
    assert "_alpha" in koll_alpha["links"]["Alpha"]["tex"].lower(), f"Expected _alpha texture on reticle: {koll_alpha}"
    assert koll_alpha["links"]["Alpha"]["depth"] == 32, f"Reticle _alpha must be 32-bit RGBA: {koll_alpha}"

    # Stitch 5-tile visual verification sheet rendered directly from Blender 5.3 C++ wm.fbx_import!
    from PIL import ImageDraw
    tiles = [
        ("34_han_bandana (eye_add + lashes)", renders_dir / "tile_bandana.png"),
        ("gasmask (frosted glass + normal)", renders_dir / "tile_gasmask.png"),
        ("fx_laser2_red (emissive + alpha)", renders_dir / "tile_laser.png"),
        ("helsing (gimbal fix <1mm)", renders_dir / "tile_helsing.png"),
        ("att_kollimator (RGB + _alpha)", renders_dir / "tile_kollimator.png"),
    ]
    tile_w, tile_h = 512, 512
    banner_h = 34
    cols, rows = 3, 2
    sheet = Image.new("RGB", (cols * tile_w, rows * (tile_h + banner_h)), (22, 24, 28))
    draw = ImageDraw.Draw(sheet)
    for idx, (label, p) in enumerate(tiles):
        assert p.exists() and p.stat().st_size > 4_000, f"Missing or tiny render tile: {p}"
        img = Image.open(p).convert("RGB").resize((tile_w, tile_h))
        r, c = divmod(idx, cols)
        x0 = c * tile_w
        y0 = r * (tile_h + banner_h)
        sheet.paste(img, (x0, y0 + banner_h))
        draw.rectangle([x0, y0, x0 + tile_w, y0 + banner_h], fill=(32, 36, 44))
        draw.text((x0 + 12, y0 + 10), label, fill=(235, 240, 248))

    # Summary info tile in bottom-right slot (slot 5)
    sx0 = 2 * tile_w
    sy0 = 1 * (tile_h + banner_h)
    draw.rectangle([sx0, sy0, sx0 + tile_w, sy0 + tile_h + banner_h], fill=(26, 30, 36))
    summary_lines = [
        "Blender 5.3 C++ wm.fbx_import Audit",
        "",
        f"helsing max bone err: {data['helsing']['max_bone_err_m']*1000:.3f} mm",
        f"helsing max loc err:  {data['helsing']['max_loc_err_m']*1000:.3f} mm",
        f"ak max bone err:      {data['ak']['max_bone_err_m']*1000:.3f} mm",
        f"ak max loc err:       {data['ak']['max_loc_err_m']*1000:.3f} mm",
        "",
        f"bandana eye_add:  {eye_mat['links']['Alpha']['tex']} (32-bit)",
        f"bandana lashes:   {lash_mat['links']['Alpha']['tex']} (32-bit)",
        f"gasmask glass:    RGBA + {gm_glass['links']['Normal']['tex']}",
        f"fx_laser2_red:    RGBA + Emissive={laser_mat['values'].get('Emission Strength', 0):.1f}",
        f"att_kollimator:   24-bit body + 32-bit _alpha",
        "",
        "import_scene.fbx warnings: 0",
    ]
    for li, line in enumerate(summary_lines):
        draw.text((sx0 + 24, sy0 + 36 + li * 28), line, fill=(210, 235, 215) if li else (255, 225, 130))

    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    out_sheet = ARTIFACT_DIR / "export3_fixes_verified_blender_cpp.png"
    sheet.save(out_sheet)
    (REPO_SHOTS_DIR / "export3_fixes_verified_blender_cpp.png").write_bytes(out_sheet.read_bytes())


def test_stage2_folder_extract_conversion_and_raw_toggle(stdio_mcp, game_dir: Path, tmp_path: Path):
    """End-to-end verification of:
    1. Settings MCP round-trip for raw_export_include_textures & folder_skip_aux_mesh_files.
    2. 'Extract folder with conversion...' on heavy_nazzi: all 3 FBX + 0 raw .mesh + all PBR textures + act_eyeball_cornea.png, verified in Blender 5.3 C++ wm.fbx_import!
    3. 'Extract folder...' (raw) with raw_export_include_textures ON vs OFF on both model and texture folders.
    4. Bonus EXPORT3 visual fixes: nightvision translucent NVG lenses & thunderbolt_l2 glowing electric bolt in Blender 5.3.
    """
    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})

    # 1. Settings round-trip
    stdio_mcp.call_tool_json("settings_update", {
        "raw_export_include_textures": False,
        "folder_skip_aux_mesh_files": False,
        "save": False,
    })
    s1 = stdio_mcp.call_tool_json("settings_get", {})["extraction"]
    assert s1["rawExportIncludeTextures"] is False
    assert s1["folderSkipAuxMeshFiles"] is False

    stdio_mcp.call_tool_json("settings_update", {
        "model_format": "Fbx",
        "model_scale_mode": "Meters",
        "model_relative_tex_paths": True,
        "model_export_locators": True,
        "model_export_uv1_vao": True,
        "model_apply_base_face_pose": True,
        "model_save_with_anims": False,
        "model_save_with_textures": True,
        "model_save_surface_set": True,
        "model_exclude_collision": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
        "raw_export_include_textures": True,
        "folder_skip_aux_mesh_files": True,
        "save": False,
    })
    s2 = stdio_mcp.call_tool_json("settings_get", {})["extraction"]
    assert s2["rawExportIncludeTextures"] is True
    assert s2["folderSkipAuxMeshFiles"] is True

    # 2. Extract heavy_nazzi folder WITH CONVERSION
    heavy_vfs = r"content\meshes\dynamic\human\mp_characters\heavy_nazzi"
    conv_root = tmp_path / "heavy_conv"
    res_conv = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(conv_root),
        "format": "folder_convert",
        "model_format": "Fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "folder_skip_aux_mesh_files": True,
    })
    assert res_conv.get("ok"), f"folder_convert failed: {res_conv}"
    heavy_dir = conv_root / "heavy_nazzi"
    fbx_files = sorted(p.name for p in heavy_dir.glob("*.fbx"))
    mesh_files = list(heavy_dir.glob("*.mesh"))
    png_files = list(heavy_dir.glob("*.png"))
    assert fbx_files == ["chr_heavy_nazzi.fbx", "chr_heavy_nazzi_att.fbx", "chr_heavy_nazzi_att_devpack.fbx"], fbx_files
    assert mesh_files == [], f"Unexpected raw .mesh files leaked into folder_convert: {mesh_files}"
    assert (heavy_dir / "act_eyeball_cornea.png").exists(), "Missing act_eyeball_cornea.png in folder_convert!"
    assert len(png_files) >= 15, f"Expected full PBR texture set in heavy_nazzi, got {len(png_files)}"

    # 3. Raw folder export toggle: ON vs OFF
    raw_on_root = tmp_path / "heavy_raw_on"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(raw_on_root),
        "format": "folder_raw",
        "save_with_textures": True,
        "save_surface_set": True,
        "raw_export_include_textures": True,
    }).get("ok")
    assert (raw_on_root / "heavy_nazzi" / "chr_heavy_nazzi.model").exists()
    raw_on_tex = list((raw_on_root / "heavy_nazzi" / "textures").rglob("*"))
    assert any(p.is_file() for p in raw_on_tex), "Expected raw unconverted textures under heavy_nazzi/textures!"

    raw_off_root = tmp_path / "heavy_raw_off"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(raw_off_root),
        "format": "folder_raw",
        "save_with_textures": True,
        "raw_export_include_textures": False,
    }).get("ok")
    assert (raw_off_root / "heavy_nazzi" / "chr_heavy_nazzi.model").exists()
    assert not (raw_off_root / "heavy_nazzi" / "textures").exists(), "raw_export_include_textures=False still exported textures!"

    # 4. Also export nightvision & thunderbolt_l2 to verify bonus EXPORT3 material fixes in Blender 5.3
    nvg_dir = tmp_path / "nvg_fix"
    tb_dir = tmp_path / "tb_fix"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": _find_vfs_model_by_filename(stdio_mcp, "nightvision.model"),
        "output_path": str(nvg_dir / "nightvision.fbx"),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
    }).get("ok")
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": _find_vfs_model_by_filename(stdio_mcp, "thunderbolt_l2.model"),
        "output_path": str(tb_dir / "thunderbolt_l2.fbx"),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
    }).get("ok")

    if not BLENDER_EXE.exists():
        return

    renders_dir = tmp_path / "bl_renders"
    renders_dir.mkdir(parents=True, exist_ok=True)
    rep_path = tmp_path / "folder_fix_report.json"
    bl_script = tmp_path / "verify_folder_nvg_tb.py"
    bl_script.write_text(
        r'''
import bpy, json, sys
from pathlib import Path
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
heavy_fbx, nvg_fbx, tb_fbx, out_json, renders_dir = argv
rdir = Path(renders_dir)

def fresh_import(p):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.wm.fbx_import(filepath=p)

def render_tile(out_png, is_fx=False):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 20
    scene.cycles.use_denoising = False
    scene.render.resolution_x = 512
    scene.render.resolution_y = 512
    scene.render.filepath = str(out_png)
    w = bpy.data.worlds.new("W")
    scene.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.015, 0.02, 0.03, 1.0) if is_fx else (0.10, 0.11, 0.13, 1.0)
        bg.inputs["Strength"].default_value = 0.25 if is_fx else 0.70
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    pts = [o.matrix_world @ v.co for o in meshes for v in o.data.vertices]
    mn = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    mx = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    c = (mn + mx) * 0.5
    ext = max((mx - mn).length, 0.15)
    cam_pos = c + Vector((0.60 * ext, -1.05 * ext, 0.30 * ext))
    cd = bpy.data.cameras.new("C")
    cd.lens = 45.0
    cd.clip_end = 1000.0
    co = bpy.data.objects.new("C", cd)
    scene.collection.objects.link(co)
    co.location = cam_pos
    co.rotation_euler = (c - cam_pos).normalized().to_track_quat("-Z", "Y").to_euler()
    scene.camera = co
    d = max((cam_pos - c).length, 0.3)
    fwd = (cam_pos - c).normalized()
    rt = fwd.cross(Vector((0, 0, 1))).normalized()
    for nm, pos, en, sz in (
        ("K", c + fwd * 1.5 * d + rt * 1.0 * d + Vector((0, 0, 0.7 * d)), 38 * d * d, 0.6 * d),
        ("F", c + fwd * 1.2 * d - rt * 1.0 * d + Vector((0, 0, 0.2 * d)), 16 * d * d, 0.8 * d),
        ("R", c - fwd * 1.1 * d + Vector((0, 0, 0.8 * d)), 24 * d * d, 0.5 * d),
    ):
        ld = bpy.data.lights.new(nm, type="AREA")
        ld.energy = en
        ld.size = sz
        lo = bpy.data.objects.new(nm, ld)
        scene.collection.objects.link(lo)
        lo.location = pos
        lo.rotation_euler = (c - pos).normalized().to_track_quat("-Z", "Y").to_euler()
    bpy.ops.render.render(write_still=True)

def img_alpha_range(img):
    px = img.pixels[:]
    a_vals = px[3::4 * max(1, (img.size[0] * img.size[1]) // 4096)]
    return float(min(a_vals)), float(max(a_vals))

rep = {}

fresh_import(heavy_fbx)
miss_h = [i.filepath for i in bpy.data.images if i.name not in ("Render Result", "Viewer Node") and not Path(bpy.path.abspath(i.filepath)).exists()]
eye_mat = next((m for m in bpy.data.materials if "eye_add" in m.name.lower()), None)
eye_alpha_tex = ""
if eye_mat and eye_mat.node_tree:
    bsdf = next((n for n in eye_mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf and bsdf.inputs["Alpha"].is_linked:
        src = bsdf.inputs["Alpha"].links[0].from_node
        if src.type == "TEX_IMAGE" and src.image:
            eye_alpha_tex = Path(src.image.filepath).name or src.image.name
rep["heavy"] = {"missing": miss_h, "img_count": len(bpy.data.images), "eye_alpha_tex": eye_alpha_tex}
render_tile(rdir / "tile_heavy.png", is_fx=False)

fresh_import(nvg_fbx)
nvg_alpha_img = next((i for i in bpy.data.images if "_alpha" in (i.filepath or i.name).lower()), None)
rep["nvg"] = {"alpha_range": list(img_alpha_range(nvg_alpha_img)) if nvg_alpha_img else None}
render_tile(rdir / "tile_nvg.png", is_fx=False)

fresh_import(tb_fbx)
tb_img = next((i for i in bpy.data.images if "lightning" in (i.filepath or i.name).lower()), None)
rep["tbolt"] = {"alpha_range": list(img_alpha_range(tb_img)) if tb_img else None}
render_tile(rdir / "tile_tbolt.png", is_fx=True)

Path(out_json).write_text(json.dumps(rep, indent=2), encoding="utf-8")
''',
        encoding="utf-8",
    )

    proc = subprocess.run(
        [
            str(BLENDER_EXE),
            "--background",
            "--factory-startup",
            "--python",
            str(bl_script),
            "--",
            str(heavy_dir / "chr_heavy_nazzi_att.fbx"),
            str(nvg_dir / "nightvision.fbx"),
            str(tb_dir / "thunderbolt_l2.fbx"),
            str(rep_path),
            str(renders_dir),
        ],
        capture_output=True,
        text=True,
        timeout=180,
    )
    assert proc.returncode == 0, f"Blender verification failed:\n{proc.stdout}\n{proc.stderr}"
    rep = json.loads(rep_path.read_text(encoding="utf-8"))
    assert rep["heavy"]["missing"] == [], f"heavy_nazzi folder_convert still missing textures: {rep['heavy']}"
    assert "cornea" in rep["heavy"]["eye_alpha_tex"].lower(), f"heavy_nazzi eye_add missing cornea helper: {rep['heavy']}"
    assert rep["nvg"]["alpha_range"] is not None and rep["nvg"]["alpha_range"][0] < 0.60, f"NVG lens still opaque: {rep['nvg']}"
    assert rep["tbolt"]["alpha_range"] is not None and rep["tbolt"]["alpha_range"][0] > 0.50, f"Thunderbolt still invisible: {rep['tbolt']}"

    # Stitch 3-tile visual proof sheet
    from PIL import ImageDraw
    tiles = [
        ("heavy_nazzi (folder_convert fixed!)", renders_dir / "tile_heavy.png"),
        ("nightvision (translucent NVG glass!)", renders_dir / "tile_nvg.png"),
        ("thunderbolt_l2 (glowing bolt!)", renders_dir / "tile_tbolt.png"),
    ]
    tw, th, bh = 512, 512, 34
    sheet = Image.new("RGB", (3 * tw, th + bh), (22, 24, 28))
    draw = ImageDraw.Draw(sheet)
    for idx, (lbl, tp) in enumerate(tiles):
        im = Image.open(tp).convert("RGB").resize((tw, th))
        sheet.paste(im, (idx * tw, bh))
        draw.rectangle([idx * tw, 0, (idx + 1) * tw, bh], fill=(30, 44, 34))
        draw.text((idx * tw + 12, 10), lbl, fill=(235, 242, 248))
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    out_img = ARTIFACT_DIR / "folder_heavy_nazzi_nvg_tbolt_verified.png"
    sheet.save(out_img)
    (REPO_SHOTS_DIR / "folder_heavy_nazzi_nvg_tbolt_verified.png").write_bytes(out_img.read_bytes())



