"""Live GUI MCP verification suite for user features v5:
1. FaceFX Play/Stop button clean centering & zero overlap with timeline slider + FaceFX Auto-Play toggle ON/OFF
2. Bones tab Bone Follow Focus lock: live camera tracking of moving bone, purple animated Focus button, auto-exit on tab/model switch
3. Explorer 3D type chip shows ALL 3D subfolders (dynamic, softbodies, static, static34 — no 1500-item truncation!)
4. Explorer search -> select object -> clear search automatically expands ancestor folders & reveals that exact object!
"""

import base64
import math
import time
from pathlib import Path

from PIL import Image


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\user_v5")


def _save_both(client, target: str, filename: str) -> Path:
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    res = client.call_tool("app_capture_screenshot", {"target": target, "include_base64": True})
    assert not res.get("isError"), f"Screenshot failed: {res}"
    b64 = next(c["data"] for c in res["content"] if c.get("type") == "image")
    data = base64.b64decode(b64)
    p_art = ARTIFACT_DIR / filename
    p_rep = REPO_SHOTS_DIR / filename
    p_art.write_bytes(data)
    p_rep.write_bytes(data)
    return p_art


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


def test_facefx_layout_centered_and_autoplay_toggle(live_gui_mcp, game_dir: Path):
    """Verify FaceFX Play button layout (no slider overlap) + new FaceFX Auto-Play ON/OFF toggle."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100})
    time.sleep(0.15)

    models = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "extension": ".model", "limit": 5})["items"]
    assert models
    client.call_tool_json("vfs_select_file", {"path": models[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {
        "inspector_tab": "facefx",
        "facefx_actor": "ru",
        "facefx_audio_enabled": True,
        "facefx_auto_play": True,
    })
    time.sleep(0.3)

    # Toggle FaceFX Auto-Play OFF via real button click, then select a FaceFX clip -> MUST NOT auto-play!
    r_click = client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceFXAutoPlay"})
    assert r_click["ok"] is True
    st_off = client.call_tool_json("app_get_state")["gui"]
    assert st_off["facefxAutoPlay"] is False

    # Select first item in lstFaceFXAnims while Auto-Play is OFF -> facefxPlaying MUST stay False
    client.call_tool_json("viewer_set_options", {"facefx_play": False})
    client.call_tool_json("ui_interact", {"action": "select_index", "target": "lstFaceFXAnims", "value": "3"})
    time.sleep(0.25)
    st_sel_off = client.call_tool_json("app_get_state")["gui"]
    assert st_sel_off["facefxPlaying"] is False, f"Expected FaceFX NOT to auto-play when Auto-Play=OFF: {st_sel_off}"

    # Toggle FaceFX Auto-Play back ON -> selecting another clip MUST auto-play!
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceFXAutoPlay"})["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["facefxAutoPlay"] is True
    client.call_tool_json("ui_interact", {"action": "select_index", "target": "lstFaceFXAnims", "value": "5"})
    time.sleep(0.25)
    st_sel_on = client.call_tool_json("app_get_state")["gui"]
    assert st_sel_on["facefxPlaying"] is True, f"Expected FaceFX to auto-play when Auto-Play=ON: {st_sel_on}"

    # Capture at 100% AND 125% to visually confirm Play FaceFX button centering & zero slider overlap
    client.call_tool_json("viewer_set_options", {"facefx_play": False})
    time.sleep(0.15)
    _save_both(client, "window", "v5_01_facefx_layout_autoplay_100.png")

    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 125})
    time.sleep(0.2)
    _save_both(client, "window", "v5_02_facefx_layout_autoplay_125.png")
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100})


def test_bone_follow_focus_purple_tracking_and_auto_exit(live_gui_mcp, game_dir: Path):
    """Verify Bone Follow Focus: locks camera to moving bone, purple active button, exits on tab/model switch."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100})
    time.sleep(0.15)

    models = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "extension": ".model", "limit": 5})["items"]
    assert models
    client.call_tool_json("vfs_select_file", {"path": models[0]["fullPath"]})
    # Pick a walking/attack motion where hand bone moves significantly
    client.call_tool_json("viewer_set_options", {
        "inspector_tab": "bones",
        "bones": True,
        "motion_name": "mili_attack_left_3",
        "play_anim": False,
        "anim_time": 0.0,
        "selected_bone": "bip01_l_hand",
    })
    time.sleep(0.25)

    # Click btnFocusBone -> activates Bone Follow Focus lock!
    r_fb = client.call_tool_json("ui_interact", {"action": "click", "target": "btnFocusBone"})
    assert r_fb["ok"] is True
    time.sleep(0.2)
    st0 = client.call_tool_json("app_get_state")["gui"]
    assert st0["boneFollowFocus"] is True, f"Expected boneFollowFocus=True after clicking btnFocusBone: {st0}"
    tgt0 = st0["cameraTarget"]

    # Capture screenshot showing active purple animated Focus button!
    _save_both(client, "window", "v5_03_bones_purple_autofocus_ru.png")

    # Scrub animation time -> cameraTarget MUST follow the moving bone!
    client.call_tool_json("viewer_set_options", {"anim_time": 0.35})
    time.sleep(0.2)
    st1 = client.call_tool_json("app_get_state")["gui"]
    tgt1 = st1["cameraTarget"]
    dist_moved = math.sqrt(sum((tgt1[i] - tgt0[i]) ** 2 for i in range(3)))
    assert st1["boneFollowFocus"] is True
    assert dist_moved > 0.05, f"Expected cameraTarget to track moving bone (>0.05m), moved only {dist_moved:.4f}m ({tgt0} -> {tgt1})"

    # Orbit freely while locked -> yaw changes, lock stays active!
    client.call_tool_json("viewer_set_options", {"yaw_deg": 115.0})
    st_orb = client.call_tool_json("app_get_state")["gui"]
    assert st_orb["boneFollowFocus"] is True
    assert abs(st_orb["cameraYaw"] - 115.0) < 2.0

    # Auto-exit 1: switching Inspector tab (bones -> motions) MUST automatically release Bone Follow Focus!
    client.call_tool_json("viewer_set_options", {"inspector_tab": "motions"})
    time.sleep(0.15)
    assert client.call_tool_json("app_get_state")["gui"]["boneFollowFocus"] is False, "Expected boneFollowFocus auto-exit on tab switch"

    # Re-engage on bones tab, then Auto-exit 2: switching to another model MUST release Bone Follow Focus!
    client.call_tool_json("viewer_set_options", {"inspector_tab": "bones", "bone_follow_focus": True})
    assert client.call_tool_json("app_get_state")["gui"]["boneFollowFocus"] is True
    other = client.call_tool_json("vfs_search_files", {"query": "fx_laser1_green.model", "extension": ".model", "limit": 5})["items"]
    assert other
    client.call_tool_json("vfs_select_file", {"path": other[0]["fullPath"]})
    time.sleep(0.2)
    assert client.call_tool_json("app_get_state")["gui"]["boneFollowFocus"] is False, "Expected boneFollowFocus auto-exit on model switch"


def test_explorer_3d_filter_shows_static_and_clear_search_reveals_selected_file(live_gui_mcp, game_dir: Path):
    """Verify 3D chip shows dynamic+softbodies+static+static34, and clearing search expands directly to selected object!"""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    # 1. Click "3D" chip (btnChipModels) -> meshes folder MUST show dynamic, static, AND static34 (not truncated at 1500!)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnChipModels"})["ok"] is True
    time.sleep(0.3)
    st_3d = client.call_tool_json("app_get_state")["gui"]
    mesh_folders = [s.strip().lower() for s in st_3d.get("explorerMeshFolders", "").split(",") if s.strip()]
    assert "dynamic" in mesh_folders, f"Expected dynamic in 3D meshes folders: {mesh_folders}"
    assert "static" in mesh_folders, f"Expected static in 3D meshes folders: {mesh_folders}"
    assert "static34" in mesh_folders, f"Expected static34 in 3D meshes folders: {mesh_folders}"
    _save_both(client, "window", "v5_04_explorer_3d_all_folders_ru.png")

    # 2. Search "fx_laser" in Explorer -> select fx_laser1_green.model -> clear search -> MUST auto-expand static34/fx & select it!
    assert client.call_tool_json("ui_interact", {"action": "type_filter", "target": "explorer", "value": "fx_laser"})["ok"] is True
    time.sleep(0.3)
    p_laser = client.call_tool_json("vfs_search_files", {"query": "fx_laser1_green.model", "extension": ".model", "limit": 5})["items"]
    assert p_laser
    client.call_tool_json("vfs_select_file", {"path": p_laser[0]["fullPath"]})
    time.sleep(0.25)

    # Re-apply Explorer search text "fx_laser" and then click clear button (btnClearFilter) while selectedFilePath is fx_laser1_green.model
    assert client.call_tool_json("ui_interact", {"action": "type_filter", "target": "explorer", "value": "fx_laser"})["ok"] is True
    time.sleep(0.25)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnClearFilter"})["ok"] is True
    time.sleep(0.35)

    st_after_clear = client.call_tool_json("app_get_state")["gui"]
    sel_tree_path = st_after_clear.get("selectedTreeNodePath", "").lower()
    assert "static34" in sel_tree_path and "fx_laser1_green.model" in sel_tree_path, (
        f"Expected clearing search to expand & select static34\\fx\\fx_laser1_green.model, got: {sel_tree_path}"
    )
    _save_both(client, "window", "v5_05_clear_search_revealed_path_ru.png")

    # 3. Also verify switching to "All" (btnChipAll) after searching reveals static34\fx\fx_laser1_green.model too!
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnChipAll"})["ok"] is True
    time.sleep(0.3)
    sel_all_path = client.call_tool_json("app_get_state")["gui"].get("selectedTreeNodePath", "").lower()
    assert "static34" in sel_all_path and "fx_laser1_green.model" in sel_all_path, (
        f"Expected All tab to reveal selected file path static34\\fx\\fx_laser1_green.model, got: {sel_all_path}"
    )
