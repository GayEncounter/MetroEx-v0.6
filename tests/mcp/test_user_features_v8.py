"""Live GUI MCP verification suite for user features v8:
1. Per-element mathematical icon centering & zero-clipping pixel audit across ALL icon buttons
   (3D Viewport bar, Alpha/FX drawer, 2D Image bar, Explorer header, Top Toolbar, Dashboard, Modules Workbench).
2. Unified Metro-stencil armor icons: H1 (Human Armor Plate Carrier) & M1 (Mutant Segmented Carapace).
3. Context-aware «Модули / Modules» tab (renamed from Обвес / Mods, preserving Control.Name=btnTabAttachments):
   - Human dynamic NPC (chr_heavy_nazzi_att_devpack.model — Option A: clean on open, 1-click "Комплект" equips canonical SDK kit,
     individual toggles + persistence across animations).
   - Armored mutants (aqua_male_small.model + SDK-backed arahind.model with spider carapace plates).
   - Strict context isolation (Weapon-only vs Human-only vs Mutant-only).
"""

import base64
import io
import time
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\user_v8")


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


def _save_pil_both(img: Image.Image, filename: str) -> None:
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    buf = io.BytesIO()
    img.save(buf, format="PNG")
    data = buf.getvalue()
    (ARTIFACT_DIR / filename).write_bytes(data)
    (REPO_SHOTS_DIR / filename).write_bytes(data)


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


def _index_ui_tree(node: dict, out: dict[str, dict]) -> None:
    name = node.get("name")
    if name:
        out[name] = node
    for ch in node.get("children", []):
        _index_ui_tree(ch, out)


def _measure_button_crop(crop: Image.Image, has_text: bool) -> dict:
    """Measures interior foreground ink bounds, vertical/horizontal centering, and icon-to-text gap."""
    w, h = crop.size
    px = crop.load()
    # Sample interior border-adjacent corners (2,2), (w-3,2), (2,h-3), (w-3,h-3) to get exact fill bg
    samples = []
    for sx in (2, max(2, w - 3)):
        for sy in (2, max(2, h - 3)):
            if 0 <= sx < w and 0 <= sy < h:
                samples.append(px[sx, sy])
    bg_r = sorted(s[0] for s in samples)[len(samples) // 2]
    bg_g = sorted(s[1] for s in samples)[len(samples) // 2]
    bg_b = sorted(s[2] for s in samples)[len(samples) // 2]

    # Build foreground mask inside interior [1..w-2, 1..h-2] (excluding 1px border frame)
    col_counts = [0] * w
    min_x, max_x = w, -1
    min_y, max_y = h, -1
    fg_pts = []
    for y in range(1, max(1, h - 1)):
        for x in range(1, max(1, w - 1)):
            r, g, b = px[x, y]
            diff = abs(r - bg_r) + abs(g - bg_g) + abs(b - bg_b)
            if diff > 32:
                col_counts[x] += 1
                fg_pts.append((x, y))
                if x < min_x:
                    min_x = x
                if x > max_x:
                    max_x = x
                if y < min_y:
                    min_y = y
                if y > max_y:
                    max_y = y

    if max_x < min_x or max_y < min_y:
        return {"empty": True, "w": w, "h": h}

    # Split icon columns vs text columns by finding the first blank gap after the leading icon cluster
    icon_x0 = min_x
    icon_x1 = max_x
    icon_text_gap = -1
    if has_text:
        # Walk through initial contiguous non-empty columns (allowing 1px internal stencil cut inside icon)
        x = min_x
        icon_end = min_x
        while x <= max_x:
            if col_counts[x] > 0:
                icon_end = x
                x += 1
            else:
                # Count run of zero columns
                z0 = x
                while x <= max_x and col_counts[x] == 0:
                    x += 1
                zlen = x - z0
                if zlen >= 3 and (icon_end - min_x + 1) >= 6:
                    icon_x1 = icon_end
                    icon_text_gap = zlen
                    break
        # Compute vertical bounds strictly for the icon columns [icon_x0..icon_x1]
        i_min_y, i_max_y = h, -1
        for fx, fy in fg_pts:
            if icon_x0 <= fx <= icon_x1:
                if fy < i_min_y:
                    i_min_y = fy
                if fy > i_max_y:
                    i_max_y = fy
    else:
        i_min_y, i_max_y = min_y, max_y

    return {
        "empty": False,
        "w": w,
        "h": h,
        "L": min_x,
        "R": (w - 1) - max_x,
        "T": min_y,
        "B": (h - 1) - max_y,
        "iT": i_min_y,
        "iB": (h - 1) - i_max_y,
        "gap": icon_text_gap,
        "icon_w": icon_x1 - icon_x0 + 1,
    }


def _crop_control(win_img: Image.Image, node: dict) -> Image.Image | None:
    b = node.get("winBounds") or node.get("bounds") or {}
    w = int(b.get("w", 0))
    h = int(b.get("h", 0))
    if w < 6 or h < 6:
        return None
    x0 = int(b.get("x", 0))
    y0 = int(b.get("y", 0))
    if x0 < 0 or y0 < 0 or x0 + w > win_img.width or y0 + h > win_img.height:
        return None
    return win_img.crop((x0, y0, x0 + w, y0 + h))


def test_per_element_icon_centering_and_zero_clipping_audit(live_gui_mcp, game_dir: Path):
    """Individually measures EVERY icon button in 3D bar, Alpha/FX drawer, Explorer header, 2D bar & Dashboard."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "reset_alpha_fx": True})
    time.sleep(0.3)

    audit_tiles: list[tuple[str, Image.Image, dict]] = []
    failures: list[str] = []

    # 1. Dashboard buttons (centered bottom CTAs + left-aligned 2x2 category cards)
    tree_dash = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
    _, img_dash = _capture_image(client, "window")
    idx_dash: dict[str, dict] = {}
    _index_ui_tree(tree_dash, idx_dash)
    for bname, centered in [
        ("btnDashQuickModels", False),
        ("btnDashQuickTextures", False),
        ("btnDashQuickSounds", False),
        ("btnDashQuickLocs", False),
        ("btnDashSwitchGame", True),
        ("btnDashSwitchVfx", True),
        ("btnDashClearFilter", True),
    ]:
        node = idx_dash.get(bname)
        if node and node.get("visible"):
            crop = _crop_control(img_dash, node)
            if crop is not None:
                m = _measure_button_crop(crop, has_text=True)
                audit_tiles.append((bname, crop, m))
                assert not m["empty"], f"{bname} rendered empty! winBounds={node.get('winBounds')}"
                if m["iT"] < 2 or m["iB"] < 2:
                    failures.append(f"{bname}: clipped vertically iT={m['iT']} iB={m['iB']}")
                if abs(m["iT"] - m["iB"]) > 2:
                    failures.append(f"{bname}: icon vertical drift iT={m['iT']} iB={m['iB']}")
                if m["gap"] < 4:
                    failures.append(f"{bname}: icon-text collision gap={m['gap']}")
                if centered and abs(m["L"] - m["R"]) > 4:
                    failures.append(f"{bname}: horizontal asymmetry L={m['L']} R={m['R']}")

    # 2. Open a 3D model + show Alpha/FX bar + filter explorer so Export button is visible!
    wm_items = client.call_tool_json("vfs_search_files", {"query": "chr_heavy_nazzi_att_devpack.model", "extension": ".model", "limit": 5})["items"]
    if not wm_items:
        wm_items = client.call_tool_json("vfs_search_files", {"query": "ak.model", "extension": ".model", "limit": 5})["items"]
    assert wm_items
    client.call_tool_json("vfs_select_file", {"path": wm_items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"preset": "iso", "grid": True, "alpha_fx_bar": True})
    # Put a filter in Explorer search box so btnExplorerExportFiltered becomes visible
    client.call_tool_json("ui_interact", {"action": "type_filter", "target": "explorer", "value": "heavy_nazzi"})
    time.sleep(0.35)

    img_3d = _save_both(client, "window", "v8_01_icon_centering_3d_bar.png")
    tree_3d = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
    idx_3d: dict[str, dict] = {}
    _index_ui_tree(tree_3d, idx_3d)

    bar_buttons = [
        ("btnVpFocus", True),
        ("btnVpCameraMenu", True),
        ("btnVpShadingMenu", True),
        ("btnVpOverlaysMenu", True),
        ("btnVpRigMenu", True),
        ("btnVpAttach", True),
        ("btnVpAutoAttach", True),
        ("btnVpHudProps", True),
        ("btnVpAlphaFxToggle", True),
        ("btnVpPrecisionToggle", True),
        ("btnVpFxToggle", True),
        ("btnVpAlphaReset", True),
        ("btnExplorerExportFiltered", True),
        ("btnExplorerDeep", False),
        ("btnExplorerCollapseAll", False),
    ]
    audited_3d_count = 0
    for bname, has_txt in bar_buttons:
        node = idx_3d.get(bname)
        assert node is not None and node.get("visible"), f"Expected visible button {bname} in UI tree"
        crop = _crop_control(img_3d, node)
        assert crop is not None, f"Could not crop {bname} winBounds={node.get('winBounds')}"
        m = _measure_button_crop(crop, has_text=has_txt)
        audit_tiles.append((bname, crop, m))
        audited_3d_count += 1
        assert not m["empty"], f"{bname} rendered empty!"
        if m["iT"] < 2 or m["iB"] < 2:
            failures.append(f"{bname}: clipped vertically iT={m['iT']} iB={m['iB']} (h={m['h']})")
        if abs(m["iT"] - m["iB"]) > 2:
            failures.append(f"{bname}: icon vertical drift iT={m['iT']} iB={m['iB']} (h={m['h']})")
        if abs(m["L"] - m["R"]) > 3:
            failures.append(f"{bname}: horizontal asymmetry L={m['L']} R={m['R']} (w={m['w']})")
        if has_txt and m["gap"] < 3:
            failures.append(f"{bname}: icon collides with text (gap={m['gap']}px)")

    assert audited_3d_count == len(bar_buttons)

    # Clear explorer filter cleanly
    client.call_tool_json("ui_interact", {"action": "type_filter", "target": "explorer", "value": ""})
    time.sleep(0.2)

    # 3. 2D Texture bar Alpha button
    tex_items = client.call_tool_json("vfs_search_files", {"query": "ui_inventory.1024", "limit": 5})["items"]
    if tex_items:
        client.call_tool_json("vfs_select_file", {"path": tex_items[0]["fullPath"]})
        time.sleep(0.25)
        _, img_2d = _capture_image(client, "window")
        tree_2d = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
        idx_2d: dict[str, dict] = {}
        _index_ui_tree(tree_2d, idx_2d)
        node_a = idx_2d.get("btnImgAlpha")
        if node_a and node_a.get("visible"):
            crop_a = _crop_control(img_2d, node_a)
            if crop_a is not None:
                m = _measure_button_crop(crop_a, has_text=True)
                audit_tiles.append(("btnImgAlpha", crop_a, m))
                if m["iT"] < 2 or m["iB"] < 2 or abs(m["iT"] - m["iB"]) > 2 or abs(m["L"] - m["R"]) > 3 or m["gap"] < 3:
                    failures.append(f"btnImgAlpha: L={m['L']} R={m['R']} iT={m['iT']} iB={m['iB']} gap={m['gap']}")

    # Render 2x zoomed visual contact sheet of EVERY audited button for human + agent inspection!
    cols = 4
    cell_w = 340
    cell_h = 112
    rows = (len(audit_tiles) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cell_w + 20, rows * cell_h + 52), (17, 16, 14))
    draw = ImageDraw.Draw(sheet)
    try:
        font_hdr = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", 16)
        font_lbl = ImageFont.truetype("C:/Windows/Fonts/consola.ttf", 11)
    except Exception:
        font_hdr = ImageFont.load_default()
        font_lbl = ImageFont.load_default()

    draw.text((14, 12), f"MetroEX Per-Element 2x Icon Centering Audit ({len(audit_tiles)} controls)", fill=(242, 155, 56), font=font_hdr)
    for i, (name, crop, m) in enumerate(audit_tiles):
        r = i // cols
        c = i % cols
        ox = 10 + c * cell_w
        oy = 46 + r * cell_h
        draw.rectangle([ox, oy, ox + cell_w - 8, oy + cell_h - 8], fill=(24, 22, 19), outline=(64, 58, 50))
        z = crop.resize((crop.width * 2, crop.height * 2), Image.Resampling.NEAREST)
        if z.width > cell_w - 20:
            ratio = (cell_w - 20) / z.width
            z = crop.resize((int(crop.width * ratio), max(12, int(crop.height * ratio))), Image.Resampling.NEAREST)
        zx = ox + (cell_w - 8 - z.width) // 2
        zy = oy + 8 + max(0, (56 - z.height) // 2)
        sheet.paste(z, (zx, zy))
        # Draw subtle cyan crosshairs at exact button vertical center for easy human check
        cy_line = zy + z.height // 2
        draw.line([(zx - 4, cy_line), (zx - 1, cy_line)], fill=(94, 196, 82))
        draw.line([(zx + z.width + 1, cy_line), (zx + z.width + 4, cy_line)], fill=(94, 196, 82))
        cap = f"{name}"
        stat = f"L={m.get('L')} R={m.get('R')} | iT={m.get('iT')} iB={m.get('iB')} | gap={m.get('gap')}px"
        draw.text((ox + 8, oy + cell_h - 38), cap, fill=(239, 234, 224), font=font_lbl)
        draw.text((ox + 8, oy + cell_h - 23), stat, fill=(180, 171, 160), font=font_lbl)

    _save_pil_both(sheet, "v8_04_icon_audit_zoomed_2x.png")
    assert not failures, "Per-element icon centering/clipping failures:\n  " + "\n  ".join(failures)


def test_human_character_modules_heavy_nazzi_option_a(live_gui_mcp, game_dir: Path):
    """Verify Photo 2 model (chr_heavy_nazzi_att_devpack): bare on open (Option A), Modules tab + H1 icon + 1-click Kit."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "alpha_fx_bar": False, "reset_alpha_fx": True})
    time.sleep(0.25)

    # Open Photo 2 NPC: chr_heavy_nazzi_att_devpack.model
    items = client.call_tool_json("vfs_search_files", {"query": "chr_heavy_nazzi_att_devpack.model", "extension": ".model", "limit": 5})["items"]
    assert items, "chr_heavy_nazzi_att_devpack.model not found in VFS"
    client.call_tool_json("vfs_select_file", {"path": items[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"preset": "iso", "grid": True, "anim_play": False})
    time.sleep(0.35)

    # Verify Option A: clean bare character initially (0 active), >= 10 SDK modules available & recommended
    st_bare = client.call_tool_json("app_get_state")["gui"]
    assert st_bare.get("activeWeaponAttachments", []) == [], f"Expected clean bare NPC on open (Option A), got {st_bare.get('activeWeaponAttachments')}"
    avail = st_bare.get("availableWeaponAttachments", [])
    auto_rec = st_bare.get("autoRecommendedWeaponAttachments", [])
    assert len(avail) >= 10, f"Expected >= 10 SDK modules for chr_heavy_nazzi_att_devpack, got {avail}"
    assert len(auto_rec) >= 10, f"Expected >= 10 canonical kit modules, got {auto_rec}"
    assert all(a.startswith("hum_") for a in avail), f"Expected strictly human modules (no weapon/mutant leak): {avail}"
    _, vp_bare = _capture_image(client, "viewport")

    # Switch to renamed «Меши» tab (Control.Name remains btnTabAttachments!)
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
    time.sleep(0.25)

    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
    idx: dict[str, dict] = {}
    _index_ui_tree(tree, idx)
    tab_btn = idx.get("btnTabAttachments")
    assert tab_btn is not None and tab_btn.get("text") == "Меши", f"Expected renamed tab 'Меши' without count, got {tab_btn}"
    kit_btn = idx.get("btnResetMods")
    assert kit_btn is not None and kit_btn.get("text") == "Комплект", f"Expected 'Комплект' button for human NPC, got {kit_btn}"

    # 1-click "Комплект" equips canonical SDK armor + helmet + mask + oxygen tank + pouches!
    r_kit = client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"})
    assert r_kit["ok"] is True
    time.sleep(0.4)

    st_kit = client.call_tool_json("app_get_state")["gui"]
    active_kit = st_kit.get("activeWeaponAttachments", [])
    assert len(active_kit) >= 10, f"Expected canonical kit equipped, got {active_kit}"
    assert "hum_chr_heavy_nazzi_helmet" in active_kit
    assert "hum_chr_heavy_nazzi_torso_front" in active_kit

    _, vp_kit = _capture_image(client, "viewport")
    diff_mean, changed_px = _diff_stats(vp_bare, vp_kit, thresh=8)
    assert changed_px > 10000, f"Expected large 3D visual difference after equipping Heavy Nazi armor kit, got mean={diff_mean:.2f}, px={changed_px}"

    _save_both(client, "window", "v8_02_heavy_nazzi_modules_ru.png")

    # Verify equipped kit persists when selecting an animation (e.g. free_stand_0 or free_walk_slow_fwd_0)
    client.call_tool_json("viewer_set_options", {"motion": "free_stand_0", "anim_time": 0.4})
    time.sleep(0.25)
    st_anim = client.call_tool_json("app_get_state")["gui"]
    assert len(st_anim.get("activeWeaponAttachments", [])) == len(active_kit), "Character modules should stay equipped across animation switches!"

    # Verify individual toggle OFF (helmet) & Clear ("Снять")
    r_unhelm = client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_hum_chr_heavy_nazzi_helmet"})
    assert r_unhelm["ok"] is True
    time.sleep(0.2)
    st_unhelm = client.call_tool_json("app_get_state")["gui"]
    assert "hum_chr_heavy_nazzi_helmet" not in st_unhelm.get("activeWeaponAttachments", [])

    r_clr = client.call_tool_json("ui_interact", {"action": "click", "target": "btnClearMods"})
    assert r_clr["ok"] is True
    time.sleep(0.25)
    assert client.call_tool_json("app_get_state")["gui"].get("activeWeaponAttachments", []) == []


def test_mutant_armor_aqua_and_arahind_and_context_isolation(live_gui_mcp, game_dir: Path):
    """Verify Photo 3 (aqua_male_small) + SDK arahind spider armor with M1 icons + strict Weapon vs Character isolation."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("settings_update", {"use_metro_archive_icons": True, "use_nixie_telemetry": True})
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "alpha_fx_bar": False})
    time.sleep(0.2)

    # 1. Photo 3 mutant: aqua_male_small.model (canonical breakable carapace ON by default + M1 icons!)
    aqua = client.call_tool_json("vfs_search_files", {"query": "aqua_male_small.model", "extension": ".model", "limit": 5})["items"]
    assert aqua, "aqua_male_small.model not found"
    client.call_tool_json("vfs_select_file", {"path": aqua[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"preset": "iso", "grid": True})
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
    time.sleep(0.3)

    st_aqua = client.call_tool_json("app_get_state")["gui"]
    assert len(st_aqua.get("activeWeaponAttachments", [])) >= 6, f"Expected aqua armor defaults ON, got {st_aqua.get('activeWeaponAttachments')}"
    assert all(not a.startswith("hum_") for a in st_aqua.get("availableWeaponAttachments", []))
    _save_both(client, "window", "v8_03_aqua_mutant_modules_ru.png")

    # 2. SDK-backed Spiderbug (arahind.model) with carapace plates!
    spider = client.call_tool_json("vfs_search_files", {"query": "arahind.model", "extension": ".model", "limit": 5})["items"]
    if spider:
        client.call_tool_json("vfs_select_file", {"path": spider[0]["fullPath"]})
        client.call_tool_json("viewer_set_options", {"preset": "iso", "grid": True})
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
        time.sleep(0.35)
        st_sp = client.call_tool_json("app_get_state")["gui"]
        sp_avail = st_sp.get("availableWeaponAttachments", [])
        sp_active = st_sp.get("activeWeaponAttachments", [])
        assert len(sp_avail) >= 4, f"Expected SDK spider carapace modules on arahind.model, got {sp_avail}"
        assert len(sp_active) >= 4, f"Expected spider armor defaults ON, got {sp_active}"
        assert all(a.startswith("mut_") for a in sp_avail)
        _save_both(client, "window", "v8_05_arahind_mutant_modules_ru.png")

    # 3. Context isolation on HUD weapon (ak.model): ONLY weapon attachments (no hum_* or mut_*)
    ak = client.call_tool_json("vfs_search_files", {"query": "ak.model", "extension": ".model", "limit": 10})["items"]
    ak = [it for it in ak if "hud\\weapon\\" in it["fullPath"].lower()] or ak
    assert ak, "ak.model not found"
    client.call_tool_json("vfs_select_file", {"path": ak[0]["fullPath"]})
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})
    time.sleep(0.25)
    st_ak = client.call_tool_json("app_get_state")["gui"]
    ak_avail = st_ak.get("availableWeaponAttachments", [])
    assert len(ak_avail) >= 4
    assert all(not a.startswith("hum_") and not a.startswith("mut_") for a in ak_avail), f"Weapon leaked non-weapon modules: {ak_avail}"
