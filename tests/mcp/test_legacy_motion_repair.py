import ctypes
import ctypes.wintypes as wt
import json
import subprocess
import time
from pathlib import Path

import pytest

from conftest import ARTIFACTS_DIR, METROEX_EXE


M33_REDUX_DIR = Path(r"D:\Games\Metro 2033 Redux")
M33_2010_DIR = Path(r"D:\Programms\Steam\steamapps\common\Metro 2033")
HAN_MODEL_PATH = r"content\meshes\dynamic\human\34_han.model"


def _require_m33_redux():
    if not (M33_REDUX_DIR / "content.vfx").exists():
        pytest.skip(f"Metro 2033 Redux folder not found: {M33_REDUX_DIR}")


def _collect_control_names(node, out_map):
    name = node.get("name") or ""
    if name:
        out_map[name] = node
    for ch in node.get("children", []) or []:
        _collect_control_names(ch, out_map)


def _measure_foot_lateral_reversal_mm_headless(client, model_path: str, motion_name: str, max_frame: int = 10) -> float:
    lat = []
    for f in range(max_frame + 1):
        bm = client.call_tool_json(
            "inspect_bone_metrics",
            {
                "path": model_path,
                "motion_name": motion_name,
                "time_sec": f / 30.0,
                "bone_filter": "bip01_l_foot",
                "partition_mode": "auto",
            },
        )
        assert bm["ok"] is True and bm["returnedBones"] >= 1
        # Lateral axis is Z in MetroEX world space (4A X swizzled to Z)
        lat.append(float(bm["bones"][0]["worldPos"][2]))

    max_rev_mm = 0.0
    for i in range(1, len(lat) - 1):
        d_prev = lat[i] - lat[i - 1]
        d_next = lat[i + 1] - lat[i]
        if d_prev * d_next < 0.0:
            rev_mm = min(abs(d_prev), abs(d_next)) * 1000.0
            if rev_mm > max_rev_mm:
                max_rev_mm = rev_mm
    return max_rev_mm


def _measure_foot_lateral_reversal_mm_live(client, max_frame: int = 10) -> float:
    lat = []
    for f in range(max_frame + 1):
        client.call_tool_json("viewer_set_options", {"play_anim": False, "anim_time": f / 30.0})
        bm = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "bip01_l_foot"})
        assert bm["ok"] is True and bm["returnedBones"] >= 1
        lat.append(float(bm["bones"][0]["worldPos"][2]))

    max_rev_mm = 0.0
    for i in range(1, len(lat) - 1):
        d_prev = lat[i] - lat[i - 1]
        d_next = lat[i + 1] - lat[i]
        if d_prev * d_next < 0.0:
            rev_mm = min(abs(d_prev), abs(d_next)) * 1000.0
            if rev_mm > max_rev_mm:
                max_rev_mm = rev_mm
    return max_rev_mm


def test_cli_repair_legacy_motions_redux_and_2010(tmp_path: Path):
    """End-to-end headless CLI test for --repair-legacy-motions (Mode A Redux, Mode B 2010, --clean replace, --clear-patches)."""
    _require_m33_redux()
    assert METROEX_EXE.exists()

    out_redux = tmp_path / "cli_redux"
    cmd_a = [
        str(METROEX_EXE),
        "--repair-legacy-motions",
        "--redux", str(M33_REDUX_DIR),
        "--scope", r"content\motions\human\ai\\",
        "--filter", "free_walk_slow_fwd_0.m2",
        "--clean",
        "--out", str(out_redux),
    ]
    res_a = subprocess.run(cmd_a, capture_output=True, text=True, timeout=60, cwd=str(METROEX_EXE.parent))
    assert res_a.returncode == 0, f"CLI Mode A failed: stdout={res_a.stdout} stderr={res_a.stderr}"
    rep_a = json.loads(res_a.stdout)
    assert rep_a["success"] is True
    assert rep_a["mode"] == "redux_self_repair"
    assert rep_a["repairedCount"] == 1
    assert rep_a["repairedFromReduxCount"] == 1
    assert rep_a["failedCount"] == 0
    assert (out_redux / "manifest.json").exists()
    assert (out_redux / "content" / "motions" / "human" / "ai" / "free_walk_slow_fwd_0.m2").exists()

    # Verify --clean atomically removes stale files from previous run
    stale = out_redux / "content" / "motions" / "stale_old_file.m2"
    stale.write_bytes(b"stale")
    assert stale.exists()
    res_a2 = subprocess.run(cmd_a, capture_output=True, text=True, timeout=60, cwd=str(METROEX_EXE.parent))
    assert res_a2.returncode == 0
    assert not stale.exists(), "--clean rebuild did not delete stale files!"

    # Verify --clear-patches removes cache cleanly
    res_clr = subprocess.run(
        [str(METROEX_EXE), "--clear-patches", "--out", str(out_redux)],
        capture_output=True, text=True, timeout=30, cwd=str(METROEX_EXE.parent),
    )
    assert res_clr.returncode == 0
    assert not out_redux.exists()

    # Mode B (Gold Master from Metro 2033 2010) if Steam folder is available
    if (M33_2010_DIR / "content.vfi").exists():
        out_2010 = tmp_path / "cli_2010"
        cmd_b = [
            str(METROEX_EXE),
            "--repair-legacy-motions",
            "--redux", str(M33_REDUX_DIR),
            "--m33-2010", str(M33_2010_DIR),
            "--scope", r"content\motions\human\ai\\",
            "--filter", "free_walk_slow_fwd_0.m2",
            "--clean",
            "--out", str(out_2010),
        ]
        res_b = subprocess.run(cmd_b, capture_output=True, text=True, timeout=60, cwd=str(METROEX_EXE.parent))
        assert res_b.returncode == 0, f"CLI Mode B failed: stdout={res_b.stdout} stderr={res_b.stderr}"
        rep_b = json.loads(res_b.stdout)
        assert rep_b["success"] is True
        assert rep_b["mode"] == "metro_2033_2010"
        assert rep_b["repairedCount"] == 1
        assert rep_b["repairedFrom2010Count"] == 1
        assert rep_b["failedCount"] == 0
        subprocess.run(
            [str(METROEX_EXE), "--clear-patches", "--out", str(out_2010)],
            capture_output=True, text=True, timeout=30, cwd=str(METROEX_EXE.parent),
        )
        assert not out_2010.exists()


def test_headless_mcp_legacy_repair_and_ab_metrics(stdio_mcp, tmp_path: Path):
    """Verify generation detection, deadzone analyzer, tool_repair_legacy_motions, and A/B FK wobble fix via headless MCP."""
    _require_m33_redux()
    patch_dir = tmp_path / "headless_patch"

    assert stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(M33_REDUX_DIR)})["ok"] is True

    # Ensure clean overlay start
    stdio_mcp.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(patch_dir)})

    # 1. inspect_model reports generation accurately
    mi = stdio_mcp.call_tool_json("inspect_model", {"path": HAN_MODEL_PATH})
    assert mi["ok"] is True
    by_name = {m["name"].lower(): m for m in mi["motions"]}
    assert by_name["free_walk_slow_fwd_0"]["generation"] == "legacy_30fps"
    assert by_name["m_free_walk_fwdr_l_l"]["generation"] == "native_120fps"
    assert by_name["face_idle_khan"]["generation"] == "static"

    # 2. Unpatched analyze_animation detects LEGACY_QUAT_W_DEADZONE on bip01_l_thigh
    an_orig = stdio_mcp.call_tool_json(
        "analyze_animation",
        {"path": HAN_MODEL_PATH, "motion_name": "free_walk_slow_fwd_0", "partition_mode": "auto"},
    )
    assert an_orig["ok"] is True
    assert an_orig["motionGeneration"] == "legacy_30fps"
    assert an_orig["loadedFromPatchOverlay"] is False
    assert an_orig["legacyQuatDeadzone"]["detected"] is True
    assert an_orig["legacyQuatDeadzone"]["worstBone"].lower() == "bip01_l_thigh"
    assert any(a["code"] == "LEGACY_QUAT_W_DEADZONE" for a in an_orig["anomalies"])

    orig_rev_mm = _measure_foot_lateral_reversal_mm_headless(stdio_mcp, HAN_MODEL_PATH, "free_walk_slow_fwd_0")
    assert orig_rev_mm > 4.0, f"Expected >4mm original boot wobble, got {orig_rev_mm:.3f}mm"

    try:
        # 3. Repair via MCP (2010 Gold Master if present, else Redux Self-Repair)
        use_2010 = (M33_2010_DIR / "content.vfi").exists()
        rep_args = {
            "action": "repair",
            "mode": "metro_2033_2010" if use_2010 else "redux_self_repair",
            "scope_folder": r"content\motions\human\ai\\",
            "name_filter": "free_walk_slow_fwd_0.m2",
            "output_dir": str(patch_dir),
            "clean_rebuild": True,
            "activate_overlay": True,
        }
        if use_2010:
            rep_args["metro2033_path"] = str(M33_2010_DIR)

        rep = stdio_mcp.call_tool_json("tool_repair_legacy_motions", rep_args)
        assert rep["success"] is True and rep["repairedCount"] == 1

        vfs_sum = stdio_mcp.call_tool_json("vfs_get_summary")
        assert vfs_sum["patchOverlay"]["enabled"] is True
        assert vfs_sum["patchOverlay"]["activePatchedFileCount"] == 1

        # 4. Patched analyze_animation reports loadedFromPatchOverlay=True and deadzone eliminated
        an_patched = stdio_mcp.call_tool_json(
            "analyze_animation",
            {"path": HAN_MODEL_PATH, "motion_name": "free_walk_slow_fwd_0", "partition_mode": "auto"},
        )
        assert an_patched["ok"] is True
        assert an_patched["loadedFromPatchOverlay"] is True
        assert an_patched["legacyQuatDeadzone"]["detected"] is False

        patched_rev_mm = _measure_foot_lateral_reversal_mm_headless(stdio_mcp, HAN_MODEL_PATH, "free_walk_slow_fwd_0")
        assert patched_rev_mm < 0.35, f"Expected <0.35mm patched boot wobble, got {patched_rev_mm:.3f}mm"

        # 5. Toggle overlay OFF via settings_update -> returns to original VFX
        stdio_mcp.call_tool_json("settings_update", {"use_patched_motions": False})
        an_off = stdio_mcp.call_tool_json(
            "analyze_animation",
            {"path": HAN_MODEL_PATH, "motion_name": "free_walk_slow_fwd_0", "partition_mode": "auto"},
        )
        assert an_off["loadedFromPatchOverlay"] is False
        off_rev_mm = _measure_foot_lateral_reversal_mm_headless(stdio_mcp, HAN_MODEL_PATH, "free_walk_slow_fwd_0")
        assert abs(off_rev_mm - orig_rev_mm) < 0.05
    finally:
        stdio_mcp.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(patch_dir)})
        stdio_mcp.call_tool_json("settings_update", {"use_patched_motions": True})


def test_live_gui_legacy_banner_ab_toggle_dialog_and_wasd_non_regression(live_gui_mcp, tmp_path: Path):
    """End-to-end live GUI test verifying:
    1) Generation filter (cmbMotionGen) and [30fps] / [30fps|PATCH] badges
    2) Explicit banner telling the user when data is overlaid from local folder vs original game VFX
    3) Live A/B toggle button (btnTogglePatchOverlay) updating FK boot wobble (6.75mm -> <0.35mm) while preserving playhead & camera
    4) Repair wizard dialog (DlgRepairLegacyMotions) opening cleanly via ui_interact
    5) Zero regression to WASD / RMB camera & zero ComboBox white-flash after clicking new controls
    """
    _require_m33_redux()
    client, proc, port = live_gui_mcp
    gui_patch_dir = tmp_path / "gui_patch"

    assert client.call_tool_json("vfs_open_game_folder", {"path": str(M33_REDUX_DIR)})["ok"] is True
    # Ensure no pre-existing overlay interferes with initial unpatched state check
    client.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(gui_patch_dir)})
    assert client.call_tool_json("vfs_select_file", {"path": HAN_MODEL_PATH})["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})

    # 1. Verify all new controls exist in live WinForms UI tree
    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
    controls = {}
    _collect_control_names(ui_tree, controls)
    for cname in ("cmbMotionGen", "pnlLegacyBanner", "lblLegacyBannerTitle", "btnTogglePatchOverlay", "btnLegacyFix", "btnOpenPatchDir"):
        assert cname in controls, f"Missing legacy patch UI control: {cname}"

    # 2. Verify generation filter dropdown (All Gen / 120fps New / 30fps 2010)
    r_all = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "All Gen"})
    assert r_all["ok"] is True
    total_all = r_all["filteredMotions"]
    r_30 = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "30fps 2010"})
    assert r_30["ok"] is True and 100 <= r_30["filteredMotions"] < total_all
    r_120 = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "120fps New"})
    assert r_120["ok"] is True and r_120["filteredMotions"] > r_30["filteredMotions"]
    client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "All Gen"})

    # 3. Select unpatched free_walk_slow_fwd_0 -> verify amber Legacy 30fps warning banner
    v0 = client.call_tool_json(
        "viewer_set_options",
        {"motion_name": "free_walk_slow_fwd_0", "play_anim": False, "anim_time": 0.20, "preset": "iso"},
    )
    assert v0["ok"] is True
    assert v0["legacyBannerVisible"] is True
    assert "legacy 30fps" in v0["legacyBannerTitle"].lower()
    assert "bip01_l_thigh" in v0["legacyBannerTitle"].lower()
    assert v0["currentMotionLoadedFromPatchOverlay"] is False

    # 4. Open DlgRepairLegacyMotions via real ui_interact & verify its controls + screenshot
    dlg_res = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "repair_legacy_motions"})
    assert dlg_res["ok"] is True
    assert "Legacy 2010" in dlg_res["title"]
    client.call_tool(
        "app_capture_screenshot",
        {"target": "dialog", "save_path": str(ARTIFACTS_DIR / "08_legacy_repair_dialog.png"), "include_base64": False},
    )
    client.call_tool_json("ui_interact", {"action": "close_dialog"})

    try:
        # 5. Build local patch overlay -> verify live GUI reloads active motion preserving playhead & camera
        cam_before = v0["cameraPosition"]
        use_2010 = (M33_2010_DIR / "content.vfi").exists()
        rep_args = {
            "action": "repair",
            "mode": "metro_2033_2010" if use_2010 else "redux_self_repair",
            "scope_folder": r"content\motions\human\ai\\",
            "name_filter": "free_walk_slow_fwd_0.m2",
            "output_dir": str(gui_patch_dir),
            "clean_rebuild": True,
            "activate_overlay": True,
        }
        if use_2010:
            rep_args["metro2033_path"] = str(M33_2010_DIR)
        rep = client.call_tool_json("tool_repair_legacy_motions", rep_args)
        assert rep["success"] is True and rep["repairedCount"] == 1

        st_patched = client.call_tool_json("app_get_state")["gui"]
        assert st_patched["usePatchedMotions"] is True
        assert st_patched["currentMotionLoadedFromPatchOverlay"] is True
        assert st_patched["legacyBannerVisible"] is True
        assert "LOCAL PATCH OVERLAY" in st_patched["legacyBannerTitle"]
        assert "not original VFX" in st_patched["legacyBannerTitle"]
        assert "Patch: ON" in st_patched["patchToggleButtonText"]
        assert abs(st_patched["animTime"] - 0.20) < 0.02, f"Playhead was reset on overlay refresh: {st_patched['animTime']}"
        cam_drift = sum((a - b) ** 2 for a, b in zip(st_patched["cameraPosition"], cam_before)) ** 0.5
        assert cam_drift < 1e-4, f"Camera moved on overlay refresh: drift={cam_drift}"

        client.call_tool(
            "app_capture_screenshot",
            {"target": "window", "save_path": str(ARTIFACTS_DIR / "09_legacy_patched_banner.png"), "include_base64": False},
        )

        # Measure live FK wobble WITH local patch ON -> must be < 0.35 mm
        patched_live_rev = _measure_foot_lateral_reversal_mm_live(client, max_frame=10)
        assert patched_live_rev < 0.35, f"Live GUI patched L_foot wobble too high: {patched_live_rev:.3f}mm"

        # 6. Click REAL WinForms live A/B toggle button (btnTogglePatchOverlay) -> switches to ORIGINAL GAME VFX
        client.call_tool_json("viewer_set_options", {"anim_time": 0.20})
        r_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTogglePatchOverlay"})
        assert r_off["ok"] is True
        assert r_off["usePatchedMotions"] is False
        assert r_off["currentMotionLoadedFromPatchOverlay"] is False
        assert "ORIGINAL GAME VFX" in r_off["legacyBannerTitle"]
        assert "Patch: OFF" in r_off["patchToggleButtonText"]

        orig_live_rev = _measure_foot_lateral_reversal_mm_live(client, max_frame=10)
        assert orig_live_rev > 4.0, f"Live GUI original L_foot wobble expected >4mm, got {orig_live_rev:.3f}mm"

        # 7. Click REAL WinForms live A/B toggle button AGAIN -> back to LOCAL PATCH OVERLAY
        r_on = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTogglePatchOverlay"})
        assert r_on["ok"] is True
        assert r_on["usePatchedMotions"] is True
        assert r_on["currentMotionLoadedFromPatchOverlay"] is True
        assert "LOCAL PATCH OVERLAY" in r_on["legacyBannerTitle"]

        patched_live_rev2 = _measure_foot_lateral_reversal_mm_live(client, max_frame=10)
        assert patched_live_rev2 < 0.35, f"Live GUI re-enabled patched wobble too high: {patched_live_rev2:.3f}mm"

        # 8. Verify ComboBoxes did not flash & WASD camera remains responsive after toggling patch controls
        st_pre_fly = client.call_tool_json("app_get_state")["gui"]
        part_p0 = st_pre_fly["partitionComboPaintCount"]
        face_p0 = st_pre_fly["faceBaseComboPaintCount"]
        pos0 = st_pre_fly["cameraPosition"]

        # Find RenderPanel HWND and send real RMB+W
        user32 = ctypes.windll.user32
        WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
        main_hwnd = [None]
        def enum_top(h, lp):
            p = wt.DWORD()
            user32.GetWindowThreadProcessId(h, ctypes.byref(p))
            if p.value == proc.pid and user32.IsWindowVisible(h):
                buf = ctypes.create_unicode_buffer(256)
                user32.GetWindowTextW(h, buf, 256)
                if "MetroEX" in buf.value:
                    main_hwnd[0] = h
                    return False
            return True
        user32.EnumWindows(WNDENUMPROC(enum_top), 0)
        rp_best = [None, 0]
        def enum_child(h, lp):
            if user32.IsWindowVisible(h):
                rc = wt.RECT()
                user32.GetWindowRect(h, ctypes.byref(rc))
                area = max(0, rc.right - rc.left) * max(0, rc.bottom - rc.top)
                has_kids = [False]
                def ck(kh, klp):
                    has_kids[0] = True
                    return False
                user32.EnumChildWindows(h, WNDENUMPROC(ck), 0)
                if not has_kids[0] and area > rp_best[1]:
                    rp_best[0], rp_best[1] = h, area
            return True
        user32.EnumChildWindows(main_hwnd[0], WNDENUMPROC(enum_child), 0)
        rp_hwnd = rp_best[0]
        assert rp_hwnd is not None

        lp = ((200 & 0xFFFF) << 16) | (200 & 0xFFFF)
        user32.PostMessageW(rp_hwnd, 0x0204, 0x0002, lp)  # WM_RBUTTONDOWN
        time.sleep(0.03)
        user32.PostMessageW(rp_hwnd, 0x0100, ord("W"), 0)  # WM_KEYDOWN W
        for s in range(1, 20):
            user32.PostMessageW(rp_hwnd, 0x0200, 0x0002, ((200 + s) << 16) | (200 + s * 2))
            time.sleep(0.01)
        user32.PostMessageW(rp_hwnd, 0x0101, ord("W"), 0)  # WM_KEYUP W
        user32.PostMessageW(rp_hwnd, 0x0205, 0, lp)        # WM_RBUTTONUP
        time.sleep(0.05)

        st_post_fly = client.call_tool_json("app_get_state")["gui"]
        moved = sum((a - b) ** 2 for a, b in zip(st_post_fly["cameraPosition"], pos0)) ** 0.5
        assert moved > 0.08, f"RMB+WASD camera failed after patch overlay toggle: moved={moved:.4f}m"
        assert st_post_fly["partitionComboPaintCount"] == part_p0
        assert st_post_fly["faceBaseComboPaintCount"] == face_p0
    finally:
        client.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(gui_patch_dir)})
        client.call_tool_json("viewer_set_options", {"use_patched_motions": True})


def test_live_gui_transition_seams_mcp_ab_comparison(live_gui_mcp, tmp_path: Path):
    """Live GUI MCP test verifying real transition seams (30->30, 120->30, 30->120) via compare_motion_seam,
    inspect_motion_curves(motion_name=...), and live A/B overlay comparison across Mode A and Mode B."""
    _require_m33_redux()
    client, proc, port = live_gui_mcp

    assert client.call_tool_json("vfs_open_game_folder", {"path": str(M33_REDUX_DIR)})["ok"] is True
    assert client.call_tool_json("vfs_select_file", {"path": HAN_MODEL_PATH})["ok"] is True

    # 1. Verify compare_motion_seam & motion_name curve inspection are exposed in live MCP tool catalog
    tools = {t["name"] for t in client.request("tools/list")["result"]["tools"]}
    assert "compare_motion_seam" in tools
    assert "inspect_motion_curves" in tools

    ic = client.call_tool_json(
        "inspect_motion_curves",
        {"motion_name": "hand_drezina_pamp_slow_to_sit_idle_0", "max_samples": 2},
    )
    assert ic["ok"] is True
    assert ic["generation"] == "legacy_30fps"
    assert ic["numFrames"] == 40

    # Real directed transition chains (30->30, 120->30, 30->120)
    transition_pairs = [
        ("hand_drezina_pamp_slow_idle_0",         "hand_drezina_pamp_slow_to_sit_idle_0"),
        ("hand_drezina_pamp_slow_0",              "hand_drezina_pamp_slow_to_sit_idle_0"),
        ("hand_drezina_pamp_slow_idle_0",         "hand_drezina_pamp_attacked_start_0"),
        ("hand_drezina_sit_idle_0",               "hand_drezina_sit_idle_to_pamp_slow_0"),
        ("com1_drezina_speak_to_sit_race",        "com1_drezina_sit_race_idle_3"),
        ("alert_gun_scare_idle",                  "alert_gun_scare_idle_to_alert"),
        ("free_stand_0",                          "free_to_map_0"),
        ("free_map_idle_0",                       "free_map_to_free_0"),
        ("free_map_to_free_0",                    "free_stand_0"),
    ]

    modes = [("redux_self_repair", tmp_path / "live_trans_modeA")]
    if (M33_2010_DIR / "content.vfi").exists():
        modes.append(("metro_2033_2010", tmp_path / "live_trans_modeB"))

    try:
        for mode_name, patch_dir in modes:
            rep_args = {
                "action": "repair",
                "mode": mode_name,
                "scope_folder": r"content\motions\human",
                "output_dir": str(patch_dir),
                "only_deadzone_affected": True,
                "clean_rebuild": True,
                "activate_overlay": True,
            }
            if mode_name == "metro_2033_2010":
                rep_args["metro2033_path"] = str(M33_2010_DIR)

            rep = client.call_tool_json("tool_repair_legacy_motions", rep_args)
            assert rep["success"] is True, f"{mode_name} repair failed: {rep}"
            assert rep["failedCount"] == 0, f"{mode_name} had failed clips: {rep}"
            assert rep["repairedCount"] >= 40

            # Live MCP seam analysis on every directed transition pair (no path needed: uses loaded GUI model!)
            for mot_a, mot_b in transition_pairs:
                seam = client.call_tool_json(
                    "compare_motion_seam",
                    {
                        "motion_a": mot_a,
                        "sample_a": "end",
                        "motion_b": mot_b,
                        "sample_b": "start",
                        "partition_mode": "auto",
                        "compare_original_vs_patched": True,
                        "top_bones": 5,
                    },
                )
                assert seam["ok"] is True, f"compare_motion_seam failed for {mot_a}->{mot_b}: {seam}"
                delta_mm = abs(float(seam["seamDeltaVsOriginal"]["maxPosDiffMmDelta"]))
                drift_a_mm = float(seam["boundaryDriftVsOriginal"]["motionAMaxPosMm"])
                drift_b_mm = float(seam["boundaryDriftVsOriginal"]["motionBMaxPosMm"])
                drift_a_deg = float(seam["boundaryDriftVsOriginal"]["motionAMaxRotDeg"])
                drift_b_deg = float(seam["boundaryDriftVsOriginal"]["motionBMaxRotDeg"])
                assert delta_mm < 0.8, (
                    f"[{mode_name}] Transition seam degraded on {mot_a} -> {mot_b}: "
                    f"orig={seam['originalVfxSeam']['maxPosDiffMm']:.2f}mm, "
                    f"patched={seam['activeSeam']['maxPosDiffMm']:.2f}mm (delta={delta_mm:.2f}mm)"
                )
                assert drift_a_mm < 0.8 and drift_b_mm < 0.8, (
                    f"[{mode_name}] Boundary drift on {mot_a} -> {mot_b}: "
                    f"driftA={drift_a_mm:.2f}mm ({drift_a_deg:.3f}deg), driftB={drift_b_mm:.2f}mm ({drift_b_deg:.3f}deg)"
                )
                assert drift_a_deg < 0.10 and drift_b_deg < 0.10

            # Also verify standalone F0 boundary of com1_drezina_speak_to_sit_race & l_02_04_burb_start (previously 7..14mm!)
            for clip_name in ("com1_drezina_speak_to_sit_race", "l_02_04_burb_start"):
                f0_check = client.call_tool_json(
                    "compare_motion_seam",
                    {
                        "motion_a": clip_name,
                        "sample_a": "start",
                        "motion_b": clip_name,
                        "sample_b": "start",
                        "compare_original_vs_patched": True,
                    },
                )
                assert f0_check["ok"] is True
                assert f0_check["boundaryDriftVsOriginal"]["motionAMaxPosMm"] < 0.8, (
                    f"[{mode_name}] {clip_name} F0 drifted: {f0_check['boundaryDriftVsOriginal']}"
                )

            # Confirm looped clip free_walk_slow_fwd_0 STILL fixes boot wobble (< 0.35mm) in live GUI
            v_walk = client.call_tool_json(
                "viewer_set_options",
                {"motion_name": "free_walk_slow_fwd_0", "play_anim": False, "anim_time": 0.0},
            )
            assert v_walk["ok"] is True and v_walk["currentMotionLoadedFromPatchOverlay"] is True
            live_wobble = _measure_foot_lateral_reversal_mm_live(client, max_frame=10)
            assert live_wobble < 0.35, f"[{mode_name}] free_walk_slow_fwd_0 wobble regressed: {live_wobble:.3f}mm"

            client.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(patch_dir)})
    finally:
        for _, patch_dir in modes:
            client.call_tool_json("tool_repair_legacy_motions", {"action": "delete", "output_dir": str(patch_dir)})
        client.call_tool_json("viewer_set_options", {"use_patched_motions": True})
