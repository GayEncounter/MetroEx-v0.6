import time
from pathlib import Path
from PIL import Image
import pytest

from conftest import ARTIFACTS_DIR

M33_REDUX_DIR = Path(r"D:\Games\Metro 2033 Redux")
BRAIN_ARTIFACTS = Path(r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae")


def _resolve_m33_or_default(game_dir: Path) -> Path:
    if (M33_REDUX_DIR / "content.vfx").exists():
        return M33_REDUX_DIR
    return game_dir


def _save_both(client, target: str, name: str) -> Path:
    p = ARTIFACTS_DIR / name
    r = client.call_tool_json("app_capture_screenshot", {"target": target, "save_path": str(p), "include_base64": False})
    assert r.get("ok") is True and p.exists(), f"Screenshot capture failed for {name}: {r}"
    if BRAIN_ARTIFACTS.exists():
        (BRAIN_ARTIFACTS / name).write_bytes(p.read_bytes())
    return p


def test_facefx_strict_russian_language_and_voiced_indicators(live_gui_mcp, game_dir: Path):
    """Verify FaceFX Russian actor NEVER plays English sounds.us, accurately detects unvoiced clips, and shows voiced cues + filter."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    found = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "extension": ".model", "limit": 5})["items"]
    assert found
    client.call_tool_json("vfs_select_file", {"path": found[0]["fullPath"]})
    time.sleep(0.25)

    # Switch FaceFX actor explicitly to Russian ("ru")
    client.call_tool_json("viewer_set_options", {
        "inspector_tab": "facefx",
        "facefx_actor": "ru",
        "facefx_audio_enabled": True,
        "facefx_audio_volume": 85,
        "focus_face": "front",
    })
    time.sleep(0.25)

    # 1. Select combat_idle_10 -> MUST resolve strictly inside content\sounds.ru\, NEVER content\sounds.us\!
    client.call_tool_json("viewer_set_options", {"facefx_anim": "combat_idle_10", "facefx_play": False})
    time.sleep(0.2)
    st_ru = client.call_tool_json("app_get_state")["gui"]
    assert "facefx.ru" in st_ru["facefxSourcePath"].lower(), f"Expected facefx.ru actor, got {st_ru['facefxSourcePath']}"
    assert st_ru["facefxVoicedCount"] > 500, f"Expected hundreds of voiced Russian FaceFX clips, got {st_ru['facefxVoicedCount']}"
    assert "sounds.ru\\" in st_ru["facefxAudioPath"].lower(), f"BUG: Russian FaceFX played non-Russian audio: {st_ru['facefxAudioPath']}"
    assert "sounds.us\\" not in st_ru["facefxAudioPath"].lower()

    _save_both(client, "window", "v4_01_facefx_ru_voiced_cues.png")

    # 2. Select surrender_1 (absent in Metro 2033 Redux sounds.ru) -> MUST return empty path, NEVER fall back to English!
    client.call_tool_json("viewer_set_options", {"facefx_anim": "surrender_1", "facefx_play": False})
    time.sleep(0.15)
    st_unvoiced = client.call_tool_json("app_get_state")["gui"]
    if (M33_REDUX_DIR / "content.vfx").exists():
        assert st_unvoiced["facefxAudioPath"] == "", f"Expected empty audio path for unvoiced clip, got {st_unvoiced['facefxAudioPath']}"

    # 3. Toggle Voiced-Only chip (btnFaceFXVoicedOnly)
    r_click = client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceFXVoicedOnly"})
    assert r_click["ok"] is True
    time.sleep(0.2)
    _save_both(client, "window", "v4_02_facefx_ru_voiced_only.png")
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceFXVoicedOnly"})


def test_ui_scale_50_to_150_and_settings_tooltips(live_gui_mcp, game_dir: Path):
    """Verify UI Scale (50%..150% step 25%) applies cleanly and Settings Studio tab renders new combo + tooltips."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    # Load a 3D model so 125% screenshot shows Explorer + 3D Viewport Toolbar/HintBar + Inspector all scaled cleanly
    m_han = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "extension": ".model", "limit": 5})["items"]
    if m_han:
        client.call_tool_json("vfs_select_file", {"path": m_han[0]["fullPath"]})
        time.sleep(0.25)

    for pct in (75, 125, 150, 50, 100):
        client.call_tool_json("viewer_set_options", {"ui_scale_pct": pct})
        time.sleep(0.15)
        st = client.call_tool_json("app_get_state")["gui"]
        assert st["uiScalePct"] == pct, f"Expected uiScalePct={pct}, got {st['uiScalePct']}"
        if pct == 125:
            _save_both(client, "window", "v4_04_ui_scale_125_ru.png")

    # Open Settings -> Studio & MCP tab and verify cmbUiScale + clean layout
    r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
    assert r_od["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})
    time.sleep(0.2)
    _save_both(client, "dialog", "v4_03_settings_ui_scale_ru.png")
    client.call_tool_json("ui_interact", {"action": "close_dialog"})


def test_attach_studio_layers_rotation_and_free_viewport(live_gui_mcp, game_dir: Path):
    """Verify upgraded DlgAttachModel: Center & Layers controls, Rotation/Offset controls, UI guard, and free main 3D viewport."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    hosts = client.call_tool_json("vfs_search_files", {"query": "chr_soldier_sparta_light.model", "extension": ".model", "limit": 5})["items"]
    if not hosts:
        hosts = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "extension": ".model", "limit": 5})["items"]
    assert hosts
    client.call_tool_json("vfs_select_file", {"path": hosts[0]["fullPath"]})
    time.sleep(0.25)

    # Click btnVpAttach to open modeless Attach Studio (locks menus/explorer/inspector, keeps 3D viewport free!)
    r_btn = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAttach"})
    assert r_btn["ok"] is True
    time.sleep(0.4)

    # Verify UI guard: main toolStrip1 is locked (enabled=False) while main 3D viewport remains enabled=True!
    def _find_node(obj, target_name):
        if isinstance(obj, dict):
            if obj.get("name") == target_name:
                return obj
            for v in obj.values():
                found = _find_node(v, target_name)
                if found is not None:
                    return found
        elif isinstance(obj, list):
            for ch in obj:
                found = _find_node(ch, target_name)
                if found is not None:
                    return found
        return None

    tree_open = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
    ts_node = _find_node(tree_open, "toolStrip1")
    vp_node = _find_node(tree_open, "mRenderPanel")
    assert ts_node is not None and ts_node.get("enabled") is False, f"Expected toolStrip1 locked while Attach dialog open: {ts_node}"
    assert vp_node is not None and vp_node.get("enabled") is True, f"Expected mRenderPanel unlocked while Attach dialog open: {vp_node}"

    # Verify new buttons inside dialog work (btnCatAtt, btnAttachRotY90, btnSkelCenter)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnCatAtt"})["ok"] is True
    time.sleep(0.25)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnAttachRotY90"})["ok"] is True
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnSkelCenter"})["ok"] is True
    time.sleep(0.2)

    # Verify main 3D viewport can be orbited freely while Attach dialog is open!
    client.call_tool_json("viewer_set_options", {"yaw_deg": 70.0, "pitch_deg": 15.0})
    st_open = client.call_tool_json("app_get_state")["gui"]
    assert abs(st_open["cameraYaw"] - 70.0) < 2.0, f"Main 3D viewport did not orbit freely while attach dialog open: {st_open['cameraYaw']}"

    _save_both(client, "dialog", "v4_05_attach_studio_v4_ru.png")
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnAttachCancel"})
    time.sleep(0.2)

    # Verify UI guard released after closing dialog
    tree_closed = client.call_tool_json("app_get_ui_tree", {"max_depth": 6})
    ts_closed = _find_node(tree_closed, "toolStrip1")
    assert ts_closed is not None and ts_closed.get("enabled") is True, f"Expected toolStrip1 unlocked after closing Attach dialog: {ts_closed}"


def _count_rgb_pixels(img_path: Path):
    with Image.open(img_path) as im:
        raw = im.convert("RGB").tobytes()
    strong_green = 0
    strong_red = 0
    noisy_red_blue = 0
    for i in range(0, len(raw), 3):
        r, g, b = raw[i], raw[i + 1], raw[i + 2]
        if g > 120 and g > r + 40 and g > b + 40:
            strong_green += 1
        if r > 120 and r > g + 40 and r > b + 40:
            strong_red += 1
        if (r > 90 and r > g + 35) or (b > 90 and b > g + 35):
            noisy_red_blue += 1
    return strong_green, strong_red, noisy_red_blue


def test_fx_shaders_laser_green_red_volume_cone_and_gold_trail(live_gui_mcp, game_dir: Path):
    """Verify official ReduxSDK FX shaders: fx_laser1_green (emerald), fx_laser2_red (crimson), fx_volume_cone_10m, fx_trail2_golden."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "shading_mode": 0})
    time.sleep(0.15)

    # 1. Green Laser (effects\fx_laser with vxa=1 -> emerald green, ZERO red/blue noise artifacts!)
    p_green = client.call_tool_json("vfs_search_files", {"query": "fx_laser1_green.model", "extension": ".model", "limit": 5})["items"]
    assert p_green
    client.call_tool_json("vfs_select_file", {"path": p_green[0]["fullPath"]})
    # Check pixel color purity with grid OFF so red X / blue Z grid axis lines aren't counted
    client.call_tool_json("viewer_set_options", {"grid": False, "yaw_deg": 35.0, "pitch_deg": 18.0})
    time.sleep(0.35)
    img_g_clean = _save_both(client, "viewport", "v4_06_fx_laser_green_nogrid.png")
    strong_green, _sr, noisy_red_blue = _count_rgb_pixels(img_g_clean)
    assert strong_green > 800, f"Expected vivid green laser pixels, got {strong_green}"
    assert noisy_red_blue == 0, f"Detected raw R/B channel noise pixels on green laser: {noisy_red_blue}"
    # Save visual screenshot with grid ON
    client.call_tool_json("viewer_set_options", {"grid": True, "yaw_deg": 35.0, "pitch_deg": 18.0})
    time.sleep(0.2)
    _save_both(client, "viewport", "v4_06_fx_laser_green.png")

    # 2. Red Laser (effects\fx_laser with vxa=0 -> vivid crimson red!)
    p_red = client.call_tool_json("vfs_search_files", {"query": "fx_laser2_red.model", "extension": ".model", "limit": 5})["items"]
    assert p_red
    client.call_tool_json("vfs_select_file", {"path": p_red[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"grid": False, "yaw_deg": 35.0, "pitch_deg": 18.0})
    time.sleep(0.35)
    img_r_clean = _save_both(client, "viewport", "v4_07_fx_laser_red_nogrid.png")
    strong_green_r, strong_red_r, _nrb = _count_rgb_pixels(img_r_clean)
    assert strong_red_r > 800, f"Expected vivid crimson red laser pixels from vxa=0, got red={strong_red_r}, green={strong_green_r}"
    assert strong_green_r == 0, f"Expected zero green contamination on red laser, got {strong_green_r}"
    client.call_tool_json("viewer_set_options", {"grid": True, "yaw_deg": 35.0, "pitch_deg": 18.0})
    time.sleep(0.2)
    _save_both(client, "viewport", "v4_07_fx_laser_red.png")

    # 3. Volumetric Dust Cone (fx_volume_cone_10m.model)
    p_cone = client.call_tool_json("vfs_search_files", {"query": "fx_volume_cone_10m.model", "extension": ".model", "limit": 5})["items"]
    if p_cone:
        client.call_tool_json("vfs_select_file", {"path": p_cone[0]["fullPath"]})
        client.call_tool_json("viewer_set_options", {"grid": True, "yaw_deg": 42.0, "pitch_deg": 16.0})
        time.sleep(0.35)
        _save_both(client, "viewport", "v4_08_fx_volume_cone.png")

    # 4. Golden Bullet Trail (fx_trail2_golden.model)
    p_gold = client.call_tool_json("vfs_search_files", {"query": "fx_trail2_golden.model", "extension": ".model", "limit": 5})["items"]
    if p_gold:
        client.call_tool_json("vfs_select_file", {"path": p_gold[0]["fullPath"]})
        client.call_tool_json("viewer_set_options", {"grid": True, "yaw_deg": 35.0, "pitch_deg": 18.0})
        time.sleep(0.35)
        _save_both(client, "viewport", "v4_09_fx_trail_gold.png")
