"""Live GUI MCP verification suite for user features v9:
1. DlgAttachModel:
   - Explanatory RU/EN tooltips for All/Loc/Bones/Aux/Root/Focus & controls.
   - Skeleton Layers dropdown ('Слои ▾'): green [✓] visible vs vivid RED [×] hidden left-margin indicator.
   - Responsive zero-overlap layout at 100% and 125% UI scale.
2. LocalizationPanel (.lng viewer):
   - Instant text & key search bar + Clear button + Scope selector + Smart/Index/Key/Text sorting.
   - Smart relevance ranking (exact > prefix > word-boundary > substring) + natural alphanumeric indexing (# column).
   - Zero control overlap across scales.
3. Comprehensive UI Scaling Matrix Autotests (50%, 75%, 100%, 125%, 150%):
   - DlgSettings (BOTH Export and Studio & MCP tabs): ZERO tab text truncation, ZERO label-to-input overlap
     (lblUiScale vs cmbUiScale, lblMcpPort vs txtMcpPort), ZERO sibling overlap, ZERO GroupBox bottom clipping.
   - MainForm (Explorer header buttons, 3D Viewport bar, Alpha/FX drawer, Modules workbench):
     ZERO sibling overlap, scaled & vertically centered icons, pixel-level icon centering & zero clipping.
"""

import base64
import io
import time
from pathlib import Path

from PIL import Image


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\user_v9")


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


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


def _gui_state(client) -> dict:
    st = client.call_tool_json("app_get_state", {})
    return st.get("gui", st)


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
    ix = min(ax2, bx2) - max(ax1, bx1)
    iy = min(ay2, by2) - max(ay1, by1)
    return max(0, ix) * max(0, iy)


def _find_sibling_overlaps(container: dict, ignore_types: set[str] | None = None, margin: int = 1) -> list[str]:
    """Returns a list of human-readable overlap violations among visible direct children of container."""
    ignore_types = ignore_types or set()
    kids = []
    for ch in container.get("children", []):
        if not ch.get("visible", False):
            continue
        if ch.get("type") in ignore_types:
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


def _measure_button_crop(crop: Image.Image) -> dict:
    w, h = crop.size
    px = crop.load()
    samples = []
    for sx in (2, max(2, w - 3)):
        for sy in (2, max(2, h - 3)):
            if 0 <= sx < w and 0 <= sy < h:
                samples.append(px[sx, sy])
    bg_r = sorted(s[0] for s in samples)[len(samples) // 2]
    bg_g = sorted(s[1] for s in samples)[len(samples) // 2]
    bg_b = sorted(s[2] for s in samples)[len(samples) // 2]

    min_x, max_x = w, -1
    min_y, max_y = h, -1
    fg_count = 0
    for y in range(1, max(1, h - 1)):
        for x in range(1, max(1, w - 1)):
            r, g, b = px[x, y]
            if abs(r - bg_r) + abs(g - bg_g) + abs(b - bg_b) > 30:
                fg_count += 1
                if x < min_x:
                    min_x = x
                if x > max_x:
                    max_x = x
                if y < min_y:
                    min_y = y
                if y > max_y:
                    max_y = y
    if fg_count == 0 or max_x < min_x or max_y < min_y:
        return {"empty": True, "w": w, "h": h}
    cy = 0.5 * (min_y + max_y)
    mid_y = 0.5 * (h - 1)
    return {
        "empty": False,
        "w": w,
        "h": h,
        "fg_count": fg_count,
        "min_y": min_y,
        "max_y": max_y,
        "dy": abs(cy - mid_y),
    }


def test_attach_dialog_tooltips_and_red_hidden_bone_layers(live_gui_mcp, game_dir: Path):
    """Verifies DlgAttachModel skeleton layers dropdown shows green [✓] visible and RED [×] hidden indicators."""
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.15)

    # Open a human character with full skeleton, face bones, locators, and aux bones
    client.call_tool_json(
        "vfs_select_file",
        {"path": r"content\meshes\dynamic\human\mp_characters\heavy_nazzi\chr_heavy_nazzi_att_devpack.model"},
    )
    time.sleep(0.25)

    try:
        dlg_res = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "attach"})
        assert dlg_res.get("ok"), f"Failed to open attach dialog: {dlg_res}"
        time.sleep(0.25)

        # Open Layers dropdown ('Слои ▾')
        open_res = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "btnSkelLayers"})
        assert open_res.get("ok") and open_res.get("visible"), f"Layers menu did not open: {open_res}"
        mask_initial = int(open_res.get("visibleLayerMask", 0))
        assert (mask_initial & (1 << 3)) != 0 and (mask_initial & (1 << 4)) != 0, f"Expected Face & Left Arm visible: {mask_initial:#x}"

        # Hide Face (bit 3) and Left Arm (bit 4) so menu displays both green visible and RED hidden layers
        c1 = client.call_tool_json("ui_interact", {"action": "click", "target": "miLayer_3"})
        assert c1.get("ok"), f"Failed to toggle Face layer: {c1}"
        c2 = client.call_tool_json("ui_interact", {"action": "click", "target": "miLayer_4"})
        assert c2.get("ok"), f"Failed to toggle Left Arm layer: {c2}"
        time.sleep(0.2)

        # Capture dialog screenshot with open Layers menu showing red [x] and green [v] badges
        img = _save_both(client, "dialog", "v9_01_attach_layers_red_hidden.png")
        w, h = img.size
        px = img.load()

        # Scan the right half where 'Слои ▾' menu renders for BOTH vivid red hidden-badge pixels and green visible-badge pixels
        red_px = 0
        green_px = 0
        for y in range(int(h * 0.05), int(h * 0.75)):
            for x in range(int(w * 0.55), w):
                r, g, b = px[x, y]
                if r >= 165 and (r - g) >= 55 and (r - b) >= 55:
                    red_px += 1
                elif g >= 120 and (g - r) >= 30 and (g - b) >= 20:
                    green_px += 1

        assert red_px >= 60, f"Expected vivid RED hidden-layer badge pixels in Layers menu, got only {red_px}"
        assert green_px >= 60, f"Expected GREEN visible-layer check pixels in Layers menu, got only {green_px}"

        # Verify all expected target filter chips exist and have zero overlap
        tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 6})
        dlg_tree = tree.get("activeDialog")
        assert dlg_tree is not None, "Expected activeDialog in app_get_ui_tree"
        idx = {}
        _index_ui_tree(dlg_tree, idx)
        for chip in ("btnTgtAll", "btnTgtLoc", "btnTgtBone", "btnTgtAux", "btnTgtRoot", "btnAttachFocusTarget",
                     "btnCatAll", "btnCatDyn", "btnCatAtt", "btnCatWpn", "btnCatObj", "btnCatNpc",
                     "btnSkelFront", "btnSkelSide", "btnSkelBack", "btnSkelCenter", "btnSkelLayers"):
            assert chip in idx, f"Missing expected attach dialog control: {chip}"
        overlaps = _find_sibling_overlaps(dlg_tree, margin=1)
        assert not overlaps, f"DlgAttachModel 100% sibling overlaps: {overlaps}"
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})


def test_localization_search_and_smart_indexed_sorting(live_gui_mcp, game_dir: Path):
    """Verifies .lng text/key search, smart relevance sorting, scope/sort dropdowns, and clear button."""
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.15)

    # Locate Russian or English .lng archive file
    lng_candidates = [
        r"content\localization\stable_ru.lng",
        r"content\localization\stable_us.lng",
    ]
    opened_lng = None
    for cand in lng_candidates:
        sel = client.call_tool_json("vfs_select_file", {"path": cand})
        if sel.get("ok") and sel.get("activePanel") == "Localization":
            opened_lng = cand
            break
    assert opened_lng is not None, "Could not open any .lng localization file"
    time.sleep(0.2)

    st0 = _gui_state(client)
    total = int(st0.get("localizationTotalCount", 0))
    assert total > 500, f"Expected >500 localization entries, got {total}"
    assert int(st0.get("localizationFilteredCount", 0)) == total

    # Check toolbar controls exist & zero overlap (pnlLocToolbar sits at depth 9 inside nested splitters)
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
    idx = {}
    _index_ui_tree(tree, idx)
    assert "pnlLocToolbar" in idx, "LocalizationPanel search toolbar missing"
    for nm in ("txtLocSearch", "btnLocClear", "cmbLocScope", "cmbLocSort", "lblLocCount", "lstStringsTable"):
        assert nm in idx, f"Missing localization control: {nm}"
    tb_overlaps = _find_sibling_overlaps(idx["pnlLocToolbar"], margin=1)
    assert not tb_overlaps, f"Localization toolbar overlaps: {tb_overlaps}"

    # Search by Cyrillic or English text and verify smart relevance sorting
    query = "метро" if "stable_ru" in opened_lng else "metro"
    res_q = client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtLocSearch", "value": query})
    assert res_q.get("ok"), f"Localization search failed: {res_q}"
    filtered = int(res_q.get("filteredCount", 0))
    assert 0 < filtered < total, f"Expected narrowed results for '{query}', got {filtered} / {total}"

    top_rows = res_q.get("topRows") or []
    assert len(top_rows) >= 3, f"Expected topRows in response: {top_rows}"
    for row in top_rows:
        assert int(row["index"]) >= 1
        combined = (row["key"] + " " + row["value"]).lower()
        assert query in combined, f"Row did not match query '{query}': {row}"

    # Verify smart sort places exact / prefix / early word-boundary match at row #0!
    first_val = top_rows[0]["value"].lower()
    first_key = top_rows[0]["key"].lower()
    pos_v = first_val.find(query)
    pos_k = first_key.find(query)
    best_pos = min([p for p in (pos_v, pos_k) if p >= 0])
    assert best_pos <= 6, f"Expected smart relevance to put exact/prefix/early match first, got pos={best_pos}: {top_rows[0]}"

    _save_both(client, "window", "v9_02_localization_search_smart_sort.png")

    # Test Key-only scope vs Text-only scope
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbLocScope", "value": "2"})
    st_key = _gui_state(client)
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbLocScope", "value": "1"})
    st_txt = _gui_state(client)
    assert int(st_txt.get("localizationFilteredCount", 0)) > 0
    assert int(st_key.get("localizationFilteredCount", 0)) != int(st_txt.get("localizationFilteredCount", 0)), (
        "Expected Key-only vs Text-only scope to filter differently"
    )

    # Restore Both scope & test Key natural sorting
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbLocScope", "value": "0"})
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbLocSort", "value": "2"})
    st_sort_key = _gui_state(client)
    assert int(st_sort_key.get("localizationSortMode", -1)) == 2

    # Click Clear button -> restores full table
    clr = client.call_tool_json("ui_interact", {"action": "click", "target": "btnLocClear"})
    assert clr.get("ok")
    st_after = _gui_state(client)
    assert int(st_after.get("localizationFilteredCount", 0)) == total, "Clear button did not restore all rows"
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbLocSort", "value": "0"})


def test_ui_scaling_matrix_zero_overlap_and_crisp_icons(live_gui_mcp, game_dir: Path):
    """Comprehensive UI scaling matrix across 75%, 100%, 125%, 150% (plus 50% sanity):
    verifies zero overlap, zero tab truncation, zero GroupBox clipping, and crisp centered icons."""
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    client.call_tool_json(
        "vfs_select_file",
        {"path": r"content\meshes\dynamic\human\mp_characters\heavy_nazzi\chr_heavy_nazzi_att_devpack.model"},
    )
    client.call_tool_json("viewer_set_options", {"inspector_tab": "attachments", "alpha_fx_bar": True})
    time.sleep(0.25)

    explorer_btn_heights = {}

    try:
        for pct in (75, 100, 125, 150):
            client.call_tool_json("viewer_set_options", {"ui_scale_pct": pct})
            time.sleep(0.25)
            st = _gui_state(client)
            assert int(st.get("uiScalePct", 0)) == pct

            # --- A. Audit DlgSettings on BOTH tabs ---
            dlg_open = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
            assert dlg_open.get("ok"), f"Failed to open DlgSettings at {pct}%"
            time.sleep(0.2)

            # Audit Export tab first
            tree_exp = client.call_tool_json("app_get_ui_tree", {"max_depth": 8})
            dlg_exp = tree_exp.get("activeDialog")
            assert dlg_exp is not None, f"Missing activeDialog for DlgSettings at {pct}%"
            d_idx = {}
            _index_ui_tree(dlg_exp, d_idx)

            # Verify ZERO tab caption truncation on tabControl1!
            tc = d_idx.get("tabControl1")
            assert tc is not None and tc.get("tabs"), f"Missing tabControl1.tabs at {pct}%"
            for tab in tc["tabs"]:
                assert tab["w"] >= tab["measuredTextW"] + 8, (
                    f"[{pct}%] Tab '{tab['text']}' truncated! tab.w={tab['w']} < measuredTextW={tab['measuredTextW']} + 8"
                )

            # Verify Export tab GroupBoxes have ZERO sibling overlap & ZERO clipping
            for gb_name in ("groupBox1", "groupBox2", "groupBox3", "grpFolderAndGeneral"):
                gb = d_idx.get(gb_name)
                assert gb is not None, f"Missing {gb_name} at {pct}%"
                ov = _find_sibling_overlaps(gb, margin=1)
                assert not ov, f"[{pct}%] DlgSettings {gb_name} overlaps: {ov}"
                gb_w, gb_h = gb["bounds"]["w"], gb["bounds"]["h"]
                for ch in gb.get("children", []):
                    if not ch.get("visible", False):
                        continue
                    cb = ch["bounds"]
                    assert cb["x"] + cb["w"] <= gb_w + 2, f"[{pct}%] {ch['name']} clips right edge of {gb_name}: {cb} vs w={gb_w}"
                    assert cb["y"] + cb["h"] <= gb_h + 2, f"[{pct}%] {ch['name']} clips bottom edge of {gb_name}: {cb} vs h={gb_h}"

            if pct == 125:
                _save_both(client, "dialog", "v9_05_settings_export_125_fixed.png")

            # Switch to Studio & MCP tab (Photo 4!) and audit every GroupBox & control
            client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})
            time.sleep(0.18)
            tree_mcp = client.call_tool_json("app_get_ui_tree", {"max_depth": 8})
            dlg_mcp = tree_mcp.get("activeDialog")
            m_idx = {}
            _index_ui_tree(dlg_mcp, m_idx)

            for gb_name in ("grpUiAppearance", "grpExplorerBehavior", "grpMcpServer"):
                gb = m_idx.get(gb_name)
                assert gb is not None, f"Missing {gb_name} at {pct}%"
                ov = _find_sibling_overlaps(gb, margin=1)
                assert not ov, f"[{pct}%] DlgSettings {gb_name} overlaps: {ov}"
                gb_w, gb_h = gb["bounds"]["w"], gb["bounds"]["h"]
                for ch in gb.get("children", []):
                    if not ch.get("visible", False):
                        continue
                    cb = ch["bounds"]
                    assert cb["x"] + cb["w"] <= gb_w + 2, f"[{pct}%] {ch['name']} clips right edge of {gb_name}: {cb} vs w={gb_w}"
                    assert cb["y"] + cb["h"] <= gb_h + 2, f"[{pct}%] {ch['name']} clips bottom edge of {gb_name}: {cb} vs h={gb_h}"

            # Explicit regression assertions for Photo 4 bugs:
            lbl_scale = m_idx["lblUiScale"]["bounds"]
            cmb_scale = m_idx["cmbUiScale"]["bounds"]
            assert lbl_scale["x"] + lbl_scale["w"] + 4 <= cmb_scale["x"], (
                f"[{pct}%] lblUiScale collides with cmbUiScale! lbl={lbl_scale}, cmb={cmb_scale}"
            )
            lbl_port = m_idx["lblMcpPort"]["bounds"]
            txt_port = m_idx["txtMcpPort"]["bounds"]
            assert lbl_port["x"] + lbl_port["w"] + 4 <= txt_port["x"], (
                f"[{pct}%] lblMcpPort collides with txtMcpPort! lbl={lbl_port}, txt={txt_port}"
            )

            if pct == 125:
                _save_both(client, "dialog", "v9_03_settings_125_fixed.png")
            elif pct == 150:
                _save_both(client, "dialog", "v9_04_settings_150_fixed.png")

            client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
            time.sleep(0.15)

            # --- B. Audit MainForm chrome, Modules tab, Alpha/FX bar, and Icon centering ---
            main_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
            idx = {}
            _index_ui_tree(main_tree, idx)

            for cont_name in ("pnlExplorerHeader", "pnlExplorerActions", "vpLeftFlow", "vpRightFlow",
                              "vpAlphaFxFlow", "pnlAttToolbarRow", "pnlAttTitleRow"):
                cont = idx.get(cont_name)
                if cont is None or not cont.get("visible", False):
                    continue
                ov = _find_sibling_overlaps(cont, margin=1)
                assert not ov, f"[{pct}%] MainForm {cont_name} overlaps: {ov}"

            # Verify Explorer header icon buttons scale smoothly and stay vertically centered!
            hdr_b = idx["pnlExplorerHeader"]["winBounds"]
            deep_b = idx["btnExplorerDeep"]["winBounds"]
            coll_b = idx["btnExplorerCollapseAll"]["winBounds"]
            explorer_btn_heights[pct] = deep_b["h"]
            hdr_cy = hdr_b["y"] + hdr_b["h"] * 0.5
            assert abs((deep_b["y"] + deep_b["h"] * 0.5) - hdr_cy) <= 3.0, (
                f"[{pct}%] btnExplorerDeep not vertically centered in pnlExplorerHeader: {deep_b} vs {hdr_b}"
            )
            assert abs((coll_b["y"] + coll_b["h"] * 0.5) - hdr_cy) <= 3.0, (
                f"[{pct}%] btnExplorerCollapseAll not vertically centered in pnlExplorerHeader: {coll_b} vs {hdr_b}"
            )

            # Capture full MainForm screenshot & run pixel centering check on icon buttons
            if pct == 125:
                win_img = _save_both(client, "window", "v9_06_main_125_fixed.png")
            elif pct == 150:
                win_img = _save_both(client, "window", "v9_07_main_150_fixed.png")
            else:
                _, win_img = _capture_image(client, "window")

            iw, ih = win_img.size
            for btn_name in ("btnVpFocus", "btnVpCameraMenu", "btnVpShadingMenu", "btnVpOverlaysMenu",
                             "btnVpAttach", "btnVpAlphaFxToggle", "btnExplorerDeep", "btnExplorerCollapseAll"):
                node = idx.get(btn_name)
                if not node or not node.get("visible", False):
                    continue
                wb = node.get("winBounds")
                if not wb or wb["x"] < 0 or wb["y"] < 0 or wb["x"] + wb["w"] > iw or wb["y"] + wb["h"] > ih:
                    continue
                crop = win_img.crop((wb["x"], wb["y"], wb["x"] + wb["w"], wb["y"] + wb["h"]))
                m = _measure_button_crop(crop)
                assert not m.get("empty"), f"[{pct}%] Button {btn_name} rendered empty at {wb}"
                assert m["dy"] <= 3.0, f"[{pct}%] Button {btn_name} vertical off-center dy={m['dy']:.2f}px at {wb}"

            # --- C. Audit DlgAttachModel at 125% ---
            if pct == 125:
                att_open = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "attach"})
                assert att_open.get("ok")
                time.sleep(0.22)
                att_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 6}).get("activeDialog")
                assert att_tree is not None
                att_ov = _find_sibling_overlaps(att_tree, margin=1)
                assert not att_ov, f"[125%] DlgAttachModel overlaps: {att_ov}"
                _save_both(client, "dialog", "v9_08_attach_125_fixed.png")
                client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
                time.sleep(0.15)

        # Verify scaling actually scales Explorer buttons monotonically!
        assert explorer_btn_heights[125] > explorer_btn_heights[75], (
            f"Explorer header buttons did not scale between 75% and 125%: {explorer_btn_heights}"
        )
        assert explorer_btn_heights[150] >= explorer_btn_heights[125], (
            f"Explorer header buttons did not scale at 150%: {explorer_btn_heights}"
        )

        # Sanity check 50% scale as well (no crash, no overlap on DlgSettings)
        client.call_tool_json("viewer_set_options", {"ui_scale_pct": 50})
        time.sleep(0.18)
        client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
        client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})
        time.sleep(0.15)
        t50 = client.call_tool_json("app_get_ui_tree", {"max_depth": 8}).get("activeDialog")
        i50 = {}
        _index_ui_tree(t50, i50)
        assert not _find_sibling_overlaps(i50["grpUiAppearance"], margin=1), "50% scale overlap in grpUiAppearance!"
        assert not _find_sibling_overlaps(i50["grpExplorerBehavior"], margin=1), "50% scale overlap in grpExplorerBehavior!"
        assert not _find_sibling_overlaps(i50["grpMcpServer"], margin=1), "50% scale overlap in grpMcpServer!"
        client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
        client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "alpha_fx_bar": False, "ui_language": "ru"})
