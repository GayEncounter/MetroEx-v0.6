"""Live GUI MCP verification suite for user features v6:
1. big_background.model (geometry\\blended_lit) no longer blows out with white reticle bloom
2. FX Shaders ON/OFF toggle via both collapsible Alpha / FX / AA Studio bar & Shading dropdown (fx_laser1_green.model)
3. Alpha controls (Mode: Auto/Opaque/Cutout/Soft, Cutoff, Opacity, Edge Smooth, Grazing-Angle Fade) + Reset
4. DX11 hardware Alpha-to-Coverage (A2C) + live MSAA (Off / 2x / 4x / 8x) on plant_osoka_02.model & plakat_05.model
"""

import base64
import io
import time
from pathlib import Path

from PIL import Image


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\user_v6")


def _capture_image(client, target: str) -> tuple[bytes, Image.Image]:
    res = client.call_tool("app_capture_screenshot", {"target": target, "include_base64": True})
    assert not res.get("isError"), f"Screenshot failed: {res}"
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


def _diff_stats(img_a: Image.Image, img_b: Image.Image, thresh: int = 8) -> tuple[float, int]:
    if img_a.size != img_b.size:
        img_b = img_b.resize(img_a.size)
    ba = img_a.tobytes()
    bb = img_b.tobytes()
    total = 0
    changed_px = 0
    for i in range(0, len(ba), 3):
        d = abs(ba[i] - bb[i]) + abs(ba[i + 1] - bb[i + 1]) + abs(ba[i + 2] - bb[i + 2])
        total += d
        if d >= thresh * 3:
            changed_px += 1
    return total / max(1, len(ba)), changed_px


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


def test_big_background_fixed_and_fx_shaders_toggle(live_gui_mcp, game_dir: Path):
    """Verify big_background.model no longer blows out pure white AND FX Shaders ON/OFF toggle works."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "reset_alpha_fx": True, "alpha_fx_bar": False})
    time.sleep(0.2)

    # 1. Photo 1 regression check: big_background.model (geometry\blended_lit) MUST NOT blow out pure white!
    bg_items = client.call_tool_json("vfs_search_files", {"query": "big_background.model", "extension": ".model", "limit": 5})["items"]
    assert bg_items, "big_background.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": bg_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"focus": True})
    time.sleep(0.25)

    _save_both(client, "window", "v6_01_big_background_fixed.png")
    _, bg_vp = _capture_image(client, "viewport")
    braw = bg_vp.tobytes()
    n_px = len(braw) // 3
    blown_white = sum(
        1 for i in range(0, len(braw), 3)
        if braw[i] >= 248 and braw[i + 1] >= 248 and braw[i + 2] >= 248
    )
    blown_ratio = blown_white / max(1, n_px)
    assert blown_ratio < 0.08, (
        f"big_background.model still looks blown-out white! blown_ratio={blown_ratio:.3f} ({blown_white}/{n_px})"
    )

    # 2. FX Shaders ON vs OFF on fx_laser1_green.model via collapsible Alpha / FX / AA bar
    laser_items = client.call_tool_json("vfs_search_files", {"query": "fx_laser1_green.model", "extension": ".model", "limit": 5})["items"]
    assert laser_items, "fx_laser1_green.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": laser_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"focus": True, "grid": True})
    time.sleep(0.2)

    # Expand Alpha / FX bar via real button click
    r_open = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAlphaFxToggle"})
    assert r_open["ok"] is True
    assert r_open["alphaFxBarVisible"] is True
    time.sleep(0.2)

    st_on = client.call_tool_json("app_get_state")["gui"]
    assert st_on["enableFxShaders"] is True
    _save_both(client, "window", "v6_02_fx_laser_on_drawer_ru.png")
    _, vp_fx_on = _capture_image(client, "viewport")

    # Click FX: ВКЛ -> FX: ВЫКЛ
    r_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpFxToggle"})
    assert r_off["ok"] is True
    assert r_off["enableFxShaders"] is False
    time.sleep(0.2)

    _save_both(client, "window", "v6_03_fx_laser_off_drawer_ru.png")
    _, vp_fx_off = _capture_image(client, "viewport")

    diff_fx, changed_fx = _diff_stats(vp_fx_on, vp_fx_off)
    assert diff_fx > 0.35 and changed_fx > 1000, (
        f"Expected visible difference between FX Shaders ON and OFF, got mean={diff_fx:.4f}, changed_px={changed_fx}"
    )

    # Toggle back ON via Shading dropdown menu item + capture Shading dropdown menu
    r_mi = client.call_tool_json("ui_interact", {"action": "click", "target": "miShadeFxShaders"})
    assert r_mi["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["enableFxShaders"] is True

    r_dd = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "btnVpShadingMenu"})
    assert r_dd["ok"] is True and r_dd["visible"] is True
    time.sleep(0.15)
    _save_both(client, "window", "v6_08_shading_menu_ru.png")
    client.call_tool_json("ui_interact", {"action": "close_popups"})


def test_alpha_controls_a2c_and_live_msaa_on_foliage_and_poster(live_gui_mcp, game_dir: Path):
    """Verify A2C + live MSAA (1x/2x/4x/8x) + Alpha Cutoff/Opacity/Edge/Angle/Override on plant & poster."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "reset_alpha_fx": True, "alpha_fx_bar": True})
    time.sleep(0.2)

    # 1. plant_osoka_02.model: compare legacy harsh 1x AA + A2C OFF + 0.10 cutoff vs crisp 4x MSAA + A2C ON + 0.35 cutoff
    plant_items = client.call_tool_json("vfs_search_files", {"query": "plant_osoka_02.model", "extension": ".model", "limit": 5})["items"]
    assert plant_items, "plant_osoka_02.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": plant_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"preset": "front", "grid": False})
    time.sleep(0.2)

    # Harsh legacy mode (AA=1x, A2C=OFF, cutoff=0.10)
    client.call_tool_json("viewer_set_options", {"msaa_samples": 1, "alpha_a2c": False, "alpha_cutoff": 0.10})
    time.sleep(0.25)
    st_harsh = client.call_tool_json("app_get_state")["gui"]
    assert st_harsh["msaaSamples"] == 1
    assert st_harsh["enableAlphaToCoverage"] is False
    _save_both(client, "window", "v6_04_plant_aa_off.png")
    _, vp_plant_harsh = _capture_image(client, "viewport")

    # Crisp A2C + 4x MSAA mode (cutoff=0.35, edge_smooth=1.0)
    client.call_tool_json("viewer_set_options", {"msaa_samples": 4, "alpha_a2c": True, "alpha_cutoff": 0.35, "alpha_edge_smooth": 1.0})
    time.sleep(0.25)
    st_a2c = client.call_tool_json("app_get_state")["gui"]
    assert st_a2c["msaaSamples"] >= 4
    assert st_a2c["enableAlphaToCoverage"] is True
    _save_both(client, "window", "v6_05_plant_a2c_on_ru.png")
    _, vp_plant_a2c = _capture_image(client, "viewport")

    diff_plant, changed_plant = _diff_stats(vp_plant_harsh, vp_plant_a2c, thresh=5)
    assert diff_plant > 0.02 and changed_plant > 500, (
        f"Expected A2C+MSAA+cutoff to visibly smooth plant_osoka_02 edges, got mean={diff_plant:.4f}, changed_px={changed_plant}"
    )

    # Verify grazing-angle fade & opacity sliders state roundtrip
    client.call_tool_json("viewer_set_options", {"alpha_angle_fade": 0.75, "alpha_opacity": 0.60, "alpha_edge_smooth": 1.40})
    st_sl = client.call_tool_json("app_get_state")["gui"]
    assert abs(st_sl["alphaAngleFade"] - 0.75) < 0.03
    assert abs(st_sl["alphaOpacityScale"] - 0.60) < 0.03
    assert abs(st_sl["alphaEdgeSoftness"] - 1.40) < 0.03

    # 2. plakat_05.model: Reset defaults, compare Auto/A2C vs Force Opaque override
    poster_items = client.call_tool_json("vfs_search_files", {"query": "plakat_05.model", "extension": ".model", "limit": 5})["items"]
    assert poster_items, "plakat_05.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": poster_items[0]["fullPath"]})
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAlphaReset"})["ok"] is True
    # plakat_05.model lies flat on the XZ floor plane (normal along +Y), so Top view frames the poster dead-on!
    client.call_tool_json("viewer_set_options", {"preset": "top", "grid": True})
    time.sleep(0.25)

    st_rst = client.call_tool_json("app_get_state")["gui"]
    assert st_rst["enableFxShaders"] is True
    assert st_rst["enableAlphaToCoverage"] is True
    assert st_rst["alphaOverrideMode"] == 0
    assert abs(st_rst["alphaCutoff"] - 0.35) < 0.02
    assert abs(st_rst["alphaOpacityScale"] - 1.0) < 0.02
    assert abs(st_rst["alphaAngleFade"] - 0.0) < 0.02
    assert st_rst["msaaSamples"] == 4

    _save_both(client, "window", "v6_06_plakat_a2c_ru.png")
    _, vp_poster_a2c = _capture_image(client, "viewport")

    # Select Alpha: Opaque via real ComboBox dropdown interaction
    r_op = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbVpAlphaMode", "value": "1"})
    assert r_op["ok"] is True
    time.sleep(0.25)
    assert client.call_tool_json("app_get_state")["gui"]["alphaOverrideMode"] == 1
    _save_both(client, "window", "v6_07_plakat_opaque.png")
    _, vp_poster_opaque = _capture_image(client, "viewport")

    diff_poster, changed_poster = _diff_stats(vp_poster_a2c, vp_poster_opaque, thresh=5)
    assert diff_poster > 0.05 and changed_poster > 300, (
        f"Expected Auto vs Force Opaque on plakat_05 to visibly differ, got mean={diff_poster:.4f}, changed_px={changed_poster}"
    )

    # 3. Verify live MSAA cycle button (btnVpAaCycle) & Shading submenu (miShadeAa2x / miShadeAa4x)
    max_msaa = client.call_tool_json("app_get_state")["gui"]["maxMsaaSamples"]
    assert max_msaa >= 4, f"Expected GPU to support >=4x MSAA, got maxMsaaSamples={max_msaa}"
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "miShadeAa2x"})["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["msaaSamples"] == 2
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAaCycle"})["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["msaaSamples"] == 4

    # Restore clean studio defaults
    client.call_tool_json("viewer_set_options", {"reset_alpha_fx": True, "alpha_fx_bar": False})
    time.sleep(0.15)
    st_final = client.call_tool_json("app_get_state")["gui"]
    assert st_final["msaaSamples"] == 4
    assert st_final["enableFxShaders"] is True
    assert st_final["enableAlphaToCoverage"] is True
    assert st_final["alphaFxBarVisible"] is False
