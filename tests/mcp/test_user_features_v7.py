"""Live GUI MCP verification suite for user features v7:
1. BC1 (DXT1A) 1-bit punchthrough alpha + wallmark_blend shader fix on nadpis_d6_3_80.model
2. Dynamic MetroGameArtPack VFS loading (unified monochrome Metro stencils, Option 5 cinema camera,
   brushed steel headers, mouse hint icon, glowing Nixie digits, gold M logo, D-6 Field Radio Terminal)
3. Weapon Attachments Workbench tab with halo-free ring-stripped centered silhouettes
4. Live toggle between Metro Archive stencils and procedural Vector icons without restarting
"""

import base64
import io
import time
from pathlib import Path

from PIL import Image


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\user_v7")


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


def test_d6_dashboard_and_bc1_wallmark_alpha_fix(live_gui_mcp, game_dir: Path):
    """Verify D-6 Field Terminal Dashboard + MetroGameArtPack load + BC1 DXT1A alpha fix on nadpis_d6_3_80.model."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "reset_alpha_fx": True})
    time.sleep(0.3)

    st = client.call_tool_json("app_get_state")["gui"]
    assert st["archiveDashboardVisible"] is True
    assert st["metroArchiveIconsLoaded"] is True, f"Expected MetroGameArtPack loaded: {st}"
    assert st["metroArchiveAtlasCount"] >= 7, f"Expected >= 7 Metro UI atlases, got {st['metroArchiveAtlasCount']}"
    assert st["hasNixieDigits"] is True
    assert st["hasRadioTerminalArt"] is True

    # 1. Capture full D-6 Field Terminal Dashboard screenshot
    _save_both(client, "window", "v7_01_dashboard_d6_terminal_ru.png")

    # 2. Verify BC1 DXT1A punchthrough alpha + wallmark_blend on nadpis_d6_3_80.model
    wm_items = client.call_tool_json("vfs_search_files", {"query": "nadpis_d6_3_80.model", "extension": ".model", "limit": 5})["items"]
    assert wm_items, "nadpis_d6_3_80.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": wm_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {
        "preset": "iso",
        "grid": True,
        "alpha_fx_bar": True,
        "alpha_mode": "auto",
    })
    time.sleep(0.3)

    _save_both(client, "window", "v7_02_nadpis_d6_fixed_auto.png")
    _, vp_auto = _capture_image(client, "viewport")

    # Compare against forced Opaque mode (simulates old black-rectangle bug!)
    client.call_tool_json("viewer_set_options", {"alpha_mode": "opaque"})
    time.sleep(0.25)
    _save_both(client, "window", "v7_03_nadpis_d6_opaque_compare.png")
    _, vp_opaque = _capture_image(client, "viewport")

    diff_mean, changed_px = _diff_stats(vp_auto, vp_opaque, thresh=6)
    assert changed_px > 25000, (
        f"Expected large visible alpha transparency difference on nadpis_d6_3_80.model (Auto vs Opaque), "
        f"got mean={diff_mean:.3f}, changed_px={changed_px}"
    )

    # Restore Auto mode
    client.call_tool_json("viewer_set_options", {"alpha_mode": "auto", "alpha_fx_bar": False})


def test_weapon_workbench_and_live_icon_style_toggle(live_gui_mcp, game_dir: Path):
    """Verify Weapon Attachments Workbench cards + live MetroArchive <-> Vector icon style switching."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "reset_alpha_fx": True, "alpha_fx_bar": False})
    time.sleep(0.25)

    # Open modular HUD weapon (AK-74 / Kalash: hud\weapon\ak_74\ak.model)
    wpn_items = client.call_tool_json("vfs_search_files", {"query": "hud\\weapon\\ak_74\\ak.model", "extension": ".model", "limit": 5})["items"]
    if not wpn_items:
        wpn_items = client.call_tool_json("vfs_search_files", {"query": "ak.model", "extension": ".model", "limit": 10})["items"]
        wpn_items = [it for it in wpn_items if "hud\\weapon\\" in it["fullPath"].lower()] or wpn_items
    assert wpn_items, "Modular AK-74 HUD weapon model not found"

    client.call_tool_json("vfs_select_file", {"path": wpn_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"preset": "iso", "grid": True, "alpha_fx_bar": True, "anim_time": 1.2})
    time.sleep(0.3)

    # Switch right inspector to Attachments ("Обвес") tab
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
    time.sleep(0.25)

    # Capture Weapon Workbench + unified 3D bar + mouse/Nixie bottom strip
    win_metro = _save_both(client, "window", "v7_04_weapon_workbench_metro_ru.png")

    # Verify clicking a workbench card CheckBox still works via MCP ui_interact!
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})

    def _find_names(node, prefix):
        out = []
        if str(node.get("name", "")).startswith(prefix):
            out.append(node["name"])
        for ch in node.get("children", []):
            out.extend(_find_names(ch, prefix))
        return out

    chk_names = _find_names(tree, "chkAtt_")
    assert len(chk_names) >= 2, f"Expected workbench chkAtt_* cards, found {chk_names}"
    r_click = client.call_tool_json("ui_interact", {"action": "click", "target": chk_names[0]})
    assert r_click["ok"] is True

    # Live toggle to procedural Vector icons + Consolas digits (no restart!)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": False, "use_nixie_telemetry": False})
    time.sleep(0.3)
    st_vec = client.call_tool_json("app_get_state")["gui"]
    assert st_vec["useMetroArchiveIcons"] is False
    assert st_vec["useNixieTelemetry"] is False
    assert st_vec["hasNixieDigits"] is False

    win_vector = _save_both(client, "window", "v7_05_vector_fallback_ru.png")
    diff_ui, changed_ui = _diff_stats(win_metro, win_vector, thresh=10)
    assert changed_ui > 2000, f"Expected visible icon/workbench update when toggling MetroArchive -> Vector, got changed_px={changed_ui}"

    # Restore MetroArchive + Nixie ON cleanly
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    time.sleep(0.2)
    st_restored = client.call_tool_json("app_get_state")["gui"]
    assert st_restored["useMetroArchiveIcons"] is True
    assert st_restored["hasNixieDigits"] is True
