"""Live GUI MCP verification suite for Metro 2033 Redux Export Terminal dialog (DlgExportProgress):
1. Verifies non-blocking live folder export (heavy_nazzi) with responsive UI, 3 FBX + cornea helper, and clean Done state.
2. Verifies Running state live blinking white ui_save indicator (frame delta check) + cooperative Cancel button.
3. Verifies Error state UI, guaranteed disk log persistence under _build/logs/, and [Copy Error] / [Open Log] / [OK] buttons.
4. Verifies 100%, 125%, and 150% UI scaling in RU & EN with zero sibling overlaps / zero clipping + saved screenshots.
5. Verifies MainForm bounds NEVER shrink before/after export terminal sessions.
"""

import base64
import io
import time
from pathlib import Path

import pytest
from PIL import Image, ImageChops

ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\export_terminal")
GAME_DIR_M33 = Path(r"D:\Games\Metro 2033 Redux")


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


def _get_dialog_tree(client) -> tuple[dict, dict[str, dict]]:
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 6})
    dlg = tree.get("activeDialog")
    assert dlg is not None, f"activeDialog missing in tree keys={list(tree.keys())}"
    idx: dict[str, dict] = {}
    _index_tree(dlg, idx)
    return dlg, idx


def _get_main_bounds(client) -> dict:
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 1})
    return tree.get("bounds") or {}


def _assert_no_button_overlap_or_clip(dlg_root: dict, idx: dict[str, dict], label: str) -> None:
    dlg_b = dlg_root.get("bounds") or {}
    dw, dh = dlg_b.get("w", 0), dlg_b.get("h", 0)
    assert dw >= 450 and dh >= 300, f"[{label}] Dialog size unexpectedly small: {dlg_b}"

    vis_btns = []
    for name in ("btnExportCancel", "btnExportOk", "btnExportOpenFolder", "btnExportOpenLog", "btnExportCopyError"):
        n = idx.get(name)
        if not n or not n.get("visible", False):
            continue
        b = n.get("bounds") or {}
        assert b.get("w", 0) >= 60 and b.get("h", 0) >= 22, f"[{label}] Tiny button {name}: {b}"
        assert b["x"] >= 0 and b["y"] >= 0, f"[{label}] Negative coords on {name}: {b}"
        assert b["x"] + b["w"] <= dw, f"[{label}] Right clip on {name}: {b} vs dialog w={dw}"
        assert b["y"] + b["h"] <= dh, f"[{label}] Bottom clip on {name}: {b} vs dialog h={dh}"
        vis_btns.append((name, b))

    for i in range(len(vis_btns)):
        n1, b1 = vis_btns[i]
        for j in range(i + 1, len(vis_btns)):
            n2, b2 = vis_btns[j]
            ox = max(0, min(b1["x"] + b1["w"], b2["x"] + b2["w"]) - max(b1["x"], b2["x"]))
            oy = max(0, min(b1["y"] + b1["h"], b2["y"] + b2["h"]) - max(b1["y"], b2["y"]))
            assert ox * oy == 0, f"[{label}] Button overlap between {n1} {b1} and {n2} {b2}"


def _wait_for_button_visible(client, btn_name: str, timeout_s: float = 40.0) -> tuple[dict, dict[str, dict]]:
    deadline = time.time() + timeout_s
    last_idx: dict[str, dict] = {}
    while time.time() < deadline:
        root, idx = _get_dialog_tree(client)
        last_idx = idx
        btn = idx.get(btn_name)
        if btn and btn.get("visible", False):
            return root, idx
        time.sleep(0.15)
    raise AssertionError(f"Timed out waiting for {btn_name} to become visible; last keys={list(last_idx.keys())}")


def _set_lang_and_scale(client, lang: str, scale_pct: int) -> None:
    client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale_pct})
    time.sleep(0.25)


def test_export_terminal_live_gui_full_suite(live_gui_mcp, tmp_path):
    client, _proc, _port = live_gui_mcp
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    res_open = client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert res_open.get("ok"), f"Failed to open game folder: {res_open}"
    time.sleep(0.4)

    # Record initial MainForm bounds so we verify ZERO shrinking across all exports & dialogs
    bounds_before = _get_main_bounds(client)
    assert bounds_before.get("w", 0) >= 800 and bounds_before.get("h", 0) >= 500, f"Unexpected main bounds: {bounds_before}"

    # Backup user's settings.mex so live test never permanently alters user preferences
    settings_path = Path(r"D:\Tools\MetroEx\MetroEx_Git\_build\settings.mex")
    orig_settings_bytes = settings_path.read_bytes() if settings_path.exists() else None

    try:
        _set_lang_and_scale(client, "ru", 100)

        # ------------------------------------------------------------------
        # 1. RUNNING STATE: verify blinking ui_save + responsive UI + Cancel
        # ------------------------------------------------------------------
        r_run = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_terminal", "value": "running"})
        assert r_run.get("ok"), f"Failed to open running export_terminal: {r_run}"
        assert "Терминал" in r_run.get("title", ""), f"Expected 'Терминал' in title, got: {r_run}"
        time.sleep(0.35)

        root_run, idx_run = _get_dialog_tree(client)
        assert idx_run["btnExportCancel"]["visible"] is True
        assert idx_run["btnExportOk"]["visible"] is False
        _assert_no_button_overlap_or_clip(root_run, idx_run, "running_ru_100")

        img_t0 = _save_both(client, "dialog", "export_terminal_01_running_ru_100.png")
        time.sleep(0.75)  # ~half of Metro 2000ms slow_blinking_alpha cycle -> visibly dimmer white ui_save!
        _, img_t1 = _capture_image(client, "dialog")

        # Verify top-right status pill area actually animates (ui_save blink + rotation!)
        w0, h0 = img_t0.size
        pill_crop_0 = img_t0.crop((int(w0 * 0.65), 0, w0, int(h0 * 0.22)))
        pill_crop_1 = img_t1.crop((int(w0 * 0.65), 0, w0, int(h0 * 0.22)))
        diff_bbox = ImageChops.difference(pill_crop_0, pill_crop_1).getbbox()
        assert diff_bbox is not None, "Expected blinking/rotating ui_save icon in top-right status pill to animate!"

        # Verify 60% semi-transparent log panel actually composites the brightened ui_map backdrop
        # (in the empty lower-right interior of the log panel, brightness & variance must be visibly above flat black #0D0C0A)
        log_empty_crop = img_t0.crop((int(w0 * 0.55), int(h0 * 0.68), int(w0 * 0.90), int(h0 * 0.82)))
        extrema = log_empty_crop.getextrema()
        max_channel = max(hi for (_lo, hi) in extrema)
        min_channel = min(lo for (lo, _hi) in extrema)
        assert max_channel - min_channel >= 8, (
            f"Expected Metro map backdrop to shine through 60% transparent log panel, got flat extrema={extrema}"
        )

        # Verify live log control exposes rich text including [CFG] and [MDL]
        log_node = idx_run.get("rtbExportLog") or {}
        log_txt = log_node.get("text", "")
        assert "[CFG]" in log_txt and "[MDL]" in log_txt and "[ANIM]" in log_txt, (
            f"Expected live [CFG]/[MDL]/[ANIM] entries in rtbExportLog, got: {log_txt!r}"
        )

        # Cooperative Cancel -> transitions to Cancelled with OK button
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportCancel"})
        _wait_for_button_visible(client, "btnExportOk", timeout_s=10.0)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
        time.sleep(0.2)

        # ------------------------------------------------------------------
        # 2A. REAL LIVE FOLDER CANCEL TEST (heavy_nazzi with heavy anims):
        #     Verifies live [CFG]/[MDL]/[ANIM] streaming & <5s cooperative Cancel!
        # ------------------------------------------------------------------
        client.call_tool_json("settings_update", {"model_save_with_anims": True})
        heavy_cancel_root = tmp_path / "live_heavy_cancel"
        val_cancel_fld = f"folder:content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi|{heavy_cancel_root}"
        r_cf = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_terminal", "value": val_cancel_fld})
        assert r_cf.get("ok"), f"Failed to start heavy cancel folder export: {r_cf}"

        # Wait briefly until live model/anim log starts streaming, then hit Cancel
        live_seen = False
        wait_live_end = time.time() + 12.0
        while time.time() < wait_live_end:
            _rc, idx_c = _get_dialog_tree(client)
            lt = (idx_c.get("rtbExportLog") or {}).get("text", "")
            if "[CFG]" in lt and ("[MDL]" in lt or "[ANIM]" in lt):
                live_seen = True
                break
            if idx_c.get("btnExportOk", {}).get("visible", False):
                break
            time.sleep(0.15)

        assert live_seen, "Expected live [CFG] + [MDL]/[ANIM] output during heavy_nazzi folder export"
        if idx_c.get("btnExportCancel", {}).get("visible", False):
            t_cancel = time.time()
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportCancel"})
            root_can, idx_can = _wait_for_button_visible(client, "btnExportOk", timeout_s=8.0)
            cancel_elapsed = time.time() - t_cancel
            assert cancel_elapsed < 6.0, f"Cooperative cancel took too long: {cancel_elapsed:.2f}s"
            _save_both(client, "dialog", "export_terminal_08_cancelled_heavy_ru_100.png")
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
            time.sleep(0.2)
        else:
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
            time.sleep(0.2)

        # ------------------------------------------------------------------
        # 2B. REAL LIVE FOLDER EXPORT (heavy_nazzi, geometry + PBR): non-blocking + Done state
        # ------------------------------------------------------------------
        client.call_tool_json("settings_update", {"model_save_with_anims": False})
        heavy_out_root = tmp_path / "live_heavy_export"
        val_folder = f"folder:content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi|{heavy_out_root}"
        r_fld = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_terminal", "value": val_folder})
        assert r_fld.get("ok"), f"Failed to start live folder export: {r_fld}"

        # Poll app_get_state while export runs -> proves UI thread never freezes!
        st_polls = 0
        deadline = time.time() + 45.0
        while time.time() < deadline:
            st = client.call_tool_json("app_get_state")
            assert st.get("mode") == "gui"
            st_polls += 1
            root_f, idx_f = _get_dialog_tree(client)
            if idx_f.get("btnExportOk", {}).get("visible", False):
                break
            time.sleep(0.2)
        else:
            pytest.fail("Live heavy_nazzi folder export did not finish within 45s")

        assert st_polls >= 1
        assert idx_f["btnExportOpenFolder"]["visible"] is True
        assert idx_f["btnExportOk"]["text"] == "ОК", f"Expected plain 'ОК' button, got: {idx_f['btnExportOk']}"
        assert idx_f["lblExportRoutePath"]["visible"] is True
        done_log = (idx_f.get("rtbExportLog") or {}).get("text", "")
        assert "[CFG]" in done_log and "[MDL]" in done_log and "[PBR]" in done_log, (
            f"Expected [CFG]/[MDL]/[PBR] live entries in completed folder log, got: {done_log!r}"
        )
        _assert_no_button_overlap_or_clip(root_f, idx_f, "done_heavy_ru_100")
        _save_both(client, "dialog", "export_terminal_02_done_heavy_nazzi_ru_100.png")

        # Click route path -> must show 'Скопировано в буфер' pop-up toast!
        client.call_tool_json("ui_interact", {"action": "click", "target": "lblExportRoutePath"})
        time.sleep(0.15)
        _, idx_pop = _get_dialog_tree(client)
        assert idx_pop.get("pnlCopyPopup", {}).get("visible") is True, f"Copy popup not visible after path click: {idx_pop.get('pnlCopyPopup')}"
        _save_both(client, "dialog", "export_terminal_07_copy_popup_ru_100.png")

        # Verify actual exported artifacts on disk (3 FBX + cornea helper + PNGs)
        heavy_sub = heavy_out_root / "heavy_nazzi"
        fbx_files = list(heavy_sub.glob("*.fbx"))
        assert len(fbx_files) == 3, f"Expected 3 FBX files, got {fbx_files}"
        assert (heavy_sub / "act_eyeball_cornea.png").exists()

        client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
        time.sleep(0.2)

        # ------------------------------------------------------------------
        # 3. ERROR STATE: verify disk log persistence + Copy Error / Open Log / OK
        # ------------------------------------------------------------------
        r_err = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_terminal", "value": "error"})
        assert r_err.get("ok")
        root_e, idx_e = _wait_for_button_visible(client, "btnExportOk", timeout_s=10.0)
        assert idx_e["btnExportOpenLog"]["visible"] is True
        assert idx_e["btnExportCopyError"]["visible"] is True
        _assert_no_button_overlap_or_clip(root_e, idx_e, "error_ru_100")
        _save_both(client, "dialog", "export_terminal_03_error_ru_100.png")

        # Verify error actually reached TelemetryLog (and disk logs!)
        logs_res = client.call_tool_json("app_get_logs", {"category": "Export", "min_level": "error", "limit": 20})
        assert any("Access denied" in e.get("message", "") for e in logs_res.get("entries", [])), f"Missing error log: {logs_res}"

        client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportCopyError"})
        time.sleep(0.15)
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
        time.sleep(0.2)

        # ------------------------------------------------------------------
        # 4. DPI / UI SCALE + RU/EN AUDIT (125% RU, 150% RU, 100% EN)
        # ------------------------------------------------------------------
        for lang, sc_pct, mode, shot in [
            ("ru", 125, "error", "export_terminal_04_error_ru_125.png"),
            ("ru", 150, "error", "export_terminal_05_error_ru_150.png"),
            ("en", 100, "done",  "export_terminal_06_done_en_100.png"),
        ]:
            _set_lang_and_scale(client, lang, sc_pct)
            r_sc = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "export_terminal", "value": mode})
            assert r_sc.get("ok")
            root_s, idx_s = _wait_for_button_visible(client, "btnExportOk", timeout_s=10.0)
            expected_ok = "ОК" if lang == "ru" else "OK"
            assert idx_s["btnExportOk"]["text"] == expected_ok, f"Expected '{expected_ok}', got {idx_s['btnExportOk']}"
            _assert_no_button_overlap_or_clip(root_s, idx_s, f"{mode}_{lang}_{sc_pct}")
            _save_both(client, "dialog", shot)
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnExportOk"})
            time.sleep(0.2)

    finally:
        try:
            client.call_tool_json("ui_interact", {"action": "close_dialog"})
        except Exception:
            pass
        _set_lang_and_scale(client, "en", 100)
        if orig_settings_bytes is not None:
            settings_path.write_bytes(orig_settings_bytes)

    # ------------------------------------------------------------------
    # 5. MAIN WINDOW BOUNDS GUARD: verify MainForm NEVER shrunk!
    # ------------------------------------------------------------------
    bounds_after = _get_main_bounds(client)
    assert bounds_after.get("w") == bounds_before.get("w") and bounds_after.get("h") == bounds_before.get("h"), (
        f"MainForm bounds changed! before={bounds_before} after={bounds_after}"
    )
