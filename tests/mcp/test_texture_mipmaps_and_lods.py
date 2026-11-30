import io
import time
from pathlib import Path

import pytest
from PIL import Image, ImageChops, ImageStat

from conftest import ARTIFACTS_DIR

REDUX_2033_DIR = Path(r"D:\Games\Metro 2033 Redux")
SHOTS_DIR = ARTIFACTS_DIR / "mip_lod_verify"


def _find_ui_node(tree: dict, name: str):
    if not isinstance(tree, dict):
        return None
    if tree.get("name") == name:
        return tree
    for child in tree.get("children", []):
        found = _find_ui_node(child, name)
        if found is not None:
            return found
    return None


def _rms_diff(img_a: Path, img_b: Path) -> float:
    a = Image.open(img_a).convert("RGB")
    b = Image.open(img_b).convert("RGB")
    if a.size != b.size:
        b = b.resize(a.size)
    diff = ImageChops.difference(a, b)
    stat = ImageStat.Stat(diff)
    return sum(stat.rms) / 3.0


def _reset_mip_defaults(client):
    client.call_tool_json(
        "viewer_set_options",
        {
            "texture_mip_global": 0,
            "texture_mip_fallback": 0,
            "texture_mip_sync_bump": True,
            "reset_texture_mip_overrides": True,
            "texture_export_all_mips": False,
            "texture_export_selected_mip_only": False,
            "texture_export_fallback_lower_mip": True,
        },
    )


def test_ekskavator_auto_textures_tab_and_mip_cascade(live_gui_mcp, tmp_path):
    if not (REDUX_2033_DIR / "content.vfx").exists():
        pytest.skip(f"Metro 2033 Redux not found at {REDUX_2033_DIR}")

    client, _, _ = live_gui_mcp
    SHOTS_DIR.mkdir(parents=True, exist_ok=True)

    try:
        client.call_tool_json("vfs_open_game_folder", {"path": str(REDUX_2033_DIR)})
        _reset_mip_defaults(client)
        client.call_tool_json("viewer_set_options", {"ui_language": "en", "inspector_tab": "motions"})

        # Open static excavator cabin model -> must auto-switch to Textures tab
        client.call_tool_json(
            "vfs_select_file",
            {"path": r"content\meshes\static\alley_props\ekskavator_kabina.model"},
        )
        time.sleep(0.25)

        st = client.call_tool_json("app_get_state")["gui"]
        assert st["inspectorTab"] == "textures", f"Expected auto-switch to textures tab, got {st['inspectorTab']}"
        assert st["availableLods"] == [0], f"Unexpected LODs for ekskavator: {st['availableLods']}"
        assert st["activeLodTriangles"] == 12036

        # Verify single-LOD disabled label in UI tree (EN)
        tree_en = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        lod_node = _find_ui_node(tree_en, "lstLods")
        assert lod_node is not None
        assert lod_node["enabled"] is False
        assert "only" in lod_node.get("text", "").lower()

        textures = {t["logicalName"]: t for t in st["modelTextures"]}
        assert r"veh\veh_ekskavator_01" in textures
        assert r"veh\veh_ekskavator_02" in textures
        assert textures[r"veh\veh_ekskavator_01"]["nativeVfsDims"] == [2048, 1024, 512]
        assert textures[r"veh\veh_ekskavator_02"]["nativeVfsDims"] == [512]

        # Capture sharp 2048 viewport baseline before forcing down to 128
        client.call_tool_json(
            "viewer_set_options",
            {"texture_mip_global": 2048, "texture_mip_fallback": 256, "preset": "iso"},
        )
        time.sleep(0.2)
        st_fb = client.call_tool_json("app_get_state")["gui"]
        tex_fb = {t["logicalName"]: t for t in st_fb["modelTextures"]}
        assert tex_fb[r"veh\veh_ekskavator_01"]["effectiveDim"] == 2048
        assert tex_fb[r"veh\veh_ekskavator_01"]["resolveSource"] == 1  # ExactGlobal
        assert tex_fb[r"veh\veh_ekskavator_02"]["effectiveDim"] == 256
        assert tex_fb[r"veh\veh_ekskavator_02"]["resolveSource"] == 2  # MissingFallback
        assert tex_fb[r"veh\veh_ekskavator_02"]["lackedGlobalTarget"] is True

        vp_2048 = SHOTS_DIR / "01a_ekskavator_vp_2048.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "viewport", "save_path": str(vp_2048), "include_base64": False},
        )

        # Switch to RU and capture full window screenshot to verify 5-tab bar + Russian Textures tab
        client.call_tool_json("viewer_set_options", {"ui_language": "ru"})
        time.sleep(0.2)
        shot_ru = SHOTS_DIR / "01_ekskavator_textures_ru.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(shot_ru), "include_base64": False},
        )
        tree_ru = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
        lod_node_ru = _find_ui_node(tree_ru, "lstLods")
        assert lod_node_ru is not None and "только" in lod_node_ru.get("text", "").lower()

        # Per-texture override: force veh_ekskavator_01 down to 128px & unlock separate bump row
        client.call_tool_json(
            "viewer_set_options",
            {
                "ui_language": "en",
                "texture_mip_override_name": r"veh\veh_ekskavator_01",
                "texture_mip_override_dim": 128,
                "texture_mip_sync_bump": False,
            },
        )
        time.sleep(0.2)
        st_ov = client.call_tool_json("app_get_state")["gui"]
        tex_ov = {t["logicalName"]: t for t in st_ov["modelTextures"]}
        assert tex_ov[r"veh\veh_ekskavator_01"]["effectiveDim"] == 128
        assert tex_ov[r"veh\veh_ekskavator_01"]["resolveSource"] == 3  # ManualOverride
        assert any(t["isBumpRow"] for t in st_ov["modelTextures"]), "Expected separate bump row when sync_bump=False"

        vp_128 = SHOTS_DIR / "02a_ekskavator_vp_128.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "viewport", "save_path": str(vp_128), "include_base64": False},
        )
        win_ov = SHOTS_DIR / "02_ekskavator_override_128_en.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(win_ov), "include_base64": False},
        )

        # Verify viewport actually changed visually between 2048px and 128px mipmaps!
        diff_rms = _rms_diff(vp_2048, vp_128)
        assert diff_rms > 0.5, f"Expected visible texture detail difference between 2048px and 128px (rms={diff_rms})"

        # Verify MCP export_asset format='model_textures' in both All Mips and Strict Selected modes
        out_all = tmp_path / "ex_all"
        res_all = client.call_tool_json(
            "export_asset",
            {
                "vfs_path": r"content\meshes\static\alley_props\ekskavator_kabina.model",
                "output_path": str(out_all),
                "format": "model_textures",
                "texture_export_all_mips": True,
            },
        )
        assert res_all["ok"] is True
        assert len(res_all["writtenFiles"]) >= 8

        out_strict = tmp_path / "ex_strict"
        res_strict = client.call_tool_json(
            "export_asset",
            {
                "vfs_path": r"content\meshes\static\alley_props\ekskavator_kabina.model",
                "output_path": str(out_strict),
                "format": "model_textures",
                "texture_export_all_mips": False,
                "texture_export_selected_mip_only": True,
                "texture_export_fallback_lower_mip": False,
                "texture_mip_global": 2048,
            },
        )
        assert res_strict["ok"] is True
        written_names = {Path(w["path"]).stem.lower() for w in res_strict["writtenFiles"]}
        assert "veh_ekskavator_01" in written_names
        assert "veh_ekskavator_02" not in written_names
    finally:
        _reset_mip_defaults(client)


def test_animated_and_static_lod_switching_live(live_gui_mcp):
    if not (REDUX_2033_DIR / "content.vfx").exists():
        pytest.skip(f"Metro 2033 Redux not found at {REDUX_2033_DIR}")

    client, _, _ = live_gui_mcp
    SHOTS_DIR.mkdir(parents=True, exist_ok=True)

    try:
        client.call_tool_json("vfs_open_game_folder", {"path": str(REDUX_2033_DIR)})
        _reset_mip_defaults(client)

        # 1. Animated multi-LOD model: aqua_male_small.model (8844 -> 3424 -> 1874 tris)
        client.call_tool_json(
            "vfs_select_file",
            {"path": r"content\meshes\dynamic\monsters\aqua_male_small\aqua_male_small.model"},
        )
        time.sleep(0.25)

        st0 = client.call_tool_json("app_get_state")["gui"]
        assert st0["inspectorTab"] == "motions", "Animated model should return from auto-switched textures tab to motions"
        assert st0["availableLods"] == [0, 1, 2]
        assert st0["activeLodTriangles"] == 8844

        # Start an animation and seek to 0.45s
        client.call_tool_json(
            "viewer_set_options",
            {"motion_index": 1, "play_anim": False, "anim_time": 0.45, "preset": "iso"},
        )
        time.sleep(0.15)
        st_anim0 = client.call_tool_json("app_get_state")["gui"]
        mot_idx = st_anim0["currentMotionIndex"]
        t_before = st_anim0["animTime"]
        assert mot_idx == 1

        aqua_lod0 = SHOTS_DIR / "03_aqua_lod0.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(aqua_lod0), "include_base64": False},
        )

        # Switch to LOD 1 and LOD 2 -> must preserve motion index & playhead time!
        client.call_tool_json("viewer_set_options", {"lod": 1})
        time.sleep(0.15)
        st_anim1 = client.call_tool_json("app_get_state")["gui"]
        assert st_anim1["currentLod"] == 1
        assert st_anim1["activeLodTriangles"] == 3424
        assert st_anim1["currentMotionIndex"] == mot_idx
        assert abs(st_anim1["animTime"] - t_before) < 0.05

        client.call_tool_json("viewer_set_options", {"lod": 2})
        time.sleep(0.15)
        st_anim2 = client.call_tool_json("app_get_state")["gui"]
        assert st_anim2["currentLod"] == 2
        assert st_anim2["activeLodTriangles"] == 1874
        assert st_anim2["currentMotionIndex"] == mot_idx
        assert abs(st_anim2["animTime"] - t_before) < 0.05

        aqua_lod2 = SHOTS_DIR / "04_aqua_lod2.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(aqua_lod2), "include_base64": False},
        )
        assert _rms_diff(aqua_lod0, aqua_lod2) > 0.5, "LOD 0 and LOD 2 renders must differ visually"

        # 2. Static multi-LOD model (MC_Lod_1_Chunk / MC_Lod_2_Chunk substream fix): car_bw_01.model
        client.call_tool_json(
            "vfs_select_file",
            {"path": r"content\meshes\static\cars\base\car_bw_01.model"},
        )
        time.sleep(0.25)
        st_car0 = client.call_tool_json("app_get_state")["gui"]
        assert st_car0["availableLods"] == [0, 1, 2]
        assert st_car0["activeLodTriangles"] == 5085
        car_lod0 = SHOTS_DIR / "05_car_lod0.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "viewport", "save_path": str(car_lod0), "include_base64": False},
        )

        client.call_tool_json("viewer_set_options", {"lod": 2})
        time.sleep(0.15)
        st_car2 = client.call_tool_json("app_get_state")["gui"]
        assert st_car2["currentLod"] == 2
        assert st_car2["activeLodTriangles"] == 955
        car_lod2 = SHOTS_DIR / "06_car_lod2.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "viewport", "save_path": str(car_lod2), "include_base64": False},
        )
        assert _rms_diff(car_lod0, car_lod2) > 0.5, "car_bw_01 LOD 0 and LOD 2 renders must differ visually"
    finally:
        _reset_mip_defaults(client)


def test_khan_textures_tab_and_settings_export_dialog_ru(live_gui_mcp):
    if not (REDUX_2033_DIR / "content.vfx").exists():
        pytest.skip(f"Metro 2033 Redux not found at {REDUX_2033_DIR}")

    client, _, _ = live_gui_mcp
    SHOTS_DIR.mkdir(parents=True, exist_ok=True)

    try:
        client.call_tool_json("vfs_open_game_folder", {"path": str(REDUX_2033_DIR)})
        _reset_mip_defaults(client)
        client.call_tool_json("viewer_set_options", {"ui_language": "ru"})

        client.call_tool_json(
            "vfs_select_file",
            {"path": r"content\meshes\dynamic\human\34_han.model"},
        )
        time.sleep(0.25)
        client.call_tool_json(
            "viewer_set_options",
            {
                "inspector_tab": "textures",
                "texture_mip_global": 2048,
                "texture_mip_fallback": 256,
                "texture_export_selected_mip_only": True,
                "texture_export_fallback_lower_mip": True,
                "focus_face": True,
            },
        )
        time.sleep(0.2)
        shot_khan = SHOTS_DIR / "07_khan_textures_ru.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(shot_khan), "include_base64": False},
        )

        # Open DlgSettings in RU and capture screenshot to verify 3 new mipmap export checkboxes + dark theme WCAG
        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
        time.sleep(0.25)
        shot_settings = SHOTS_DIR / "08_settings_export_ru.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {"target": "dialog", "save_path": str(shot_settings), "include_base64": False},
        )
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)
    finally:
        _reset_mip_defaults(client)
        client.call_tool_json("viewer_set_options", {"ui_language": "en"})
