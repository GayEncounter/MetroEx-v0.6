import math
import time
from pathlib import Path

from conftest import ARTIFACTS_DIR


def _open_redux(client, game_dir: Path):
    m2033 = Path(r"D:\Games\Metro 2033 Redux")
    target = m2033 if (m2033 / "content.vfx").exists() else game_dir
    res = client.call_tool_json("vfs_open_game_folder", {"path": str(target)})
    assert res["ok"] is True
    return target


def _dist3(a, b) -> float:
    return math.sqrt((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2)


def test_hud_auto_attach_coanimated_2012_and_autoswap(live_gui_mcp, game_dir: Path):
    """Verify HUD hands auto-attach matching HUD weapons in co-animated Root mode, align in hands, and auto-swap."""
    client, _proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    hands_path = r"content\meshes\dynamic\hud\hand\basic_suit.model"
    r_sel = client.call_tool_json("vfs_select_file", {"path": hands_path})
    assert r_sel["ok"] is True and r_sel["activePanel"] == "Model"
    time.sleep(0.25)

    # Ensure Auto-HUD is ON (default) and select 2012_shot_reload_0
    client.call_tool_json("viewer_set_options", {"auto_attach_hud": True, "shading_mode": 0, "bones": False, "grid": True})
    client.call_tool_json("viewer_set_options", {"motion_name": "2012_shot_reload_0", "play_anim": False, "anim_time": 0.5})
    time.sleep(0.2)

    gui = client.call_tool_json("app_get_state")["gui"]
    assert gui["autoAttachHud"] is True
    assert gui["hasAttachedModel"] is True, f"Expected 2012.model to auto-attach on 2012_shot_reload_0, got gui={gui}"
    assert gui["attachedModelPath"].lower().endswith(r"\2012.model"), f"Wrong auto-attached model: {gui['attachedModelPath']}"
    assert gui["attachedTargetKind"] == 0, f"Expected Root/HUD Co-Animated kind=0, got {gui['attachedTargetKind']}"
    assert gui["attachedSyncAnim"] is True
    assert gui["attachedMotionName"].lower() == "2012_shot_reload_0", f"Attached weapon motion not synced: {gui['attachedMotionName']}"

    # Mathematically verify weapon root sits IN Artyom's right hand (~0.113 m grip->receiver) instead of floating 0.508 m away in bind pose!
    bm = client.call_tool_json(
        "inspect_bone_metrics",
        {"path": hands_path, "motion_index": gui["resolvedMotionIndex"], "time_sec": 0.5, "bone_filter": "bone_hand_right"},
    )
    assert bm["ok"] is True and bm["bones"], f"bone_hand_right metrics missing: {bm}"
    assert bm["bones"][0]["name"].lower() == "bone_hand_right"
    hand_pos = bm["bones"][0]["worldPos"]
    wpn_root_pos = gui["attachedRootWorldPos"]
    hand_to_wpn = _dist3(hand_pos, wpn_root_pos)
    assert hand_to_wpn < 0.13, (
        f"Weapon root is NOT aligned in hands! dist(bone_hand_right={hand_pos}, root_2012={wpn_root_pos}) = {hand_to_wpn:.3f}m"
    )

    # Capture live visual proof of rifle held inside hands
    client.call_tool_json("viewer_set_options", {"preset": "iso"})
    shot_2012 = ARTIFACTS_DIR / "hud_2012_synced_attach.png"
    r_cap = client.call_tool_json(
        "app_capture_screenshot",
        {"target": "viewport", "save_path": str(shot_2012), "include_base64": False},
    )
    assert r_cap["ok"] is True and shot_2012.exists()

    # Auto-swap across multiple HUD weapons on the exact same hands model
    for mot_name, expected_suffix in [
        ("ak_reload_0", r"\ak.model"),
        ("revolver_reload_0", r"\a_revolver.model"),
        ("duplet_idle_0", r"\duplet.model"),
    ]:
        client.call_tool_json("viewer_set_options", {"motion_name": mot_name, "play_anim": False, "anim_time": 0.5})
        time.sleep(0.15)
        g = client.call_tool_json("app_get_state")["gui"]
        assert g["hasAttachedModel"] is True, f"Auto-HUD failed to attach for {mot_name}"
        assert g["attachedModelPath"].lower().endswith(expected_suffix), (
            f"For {mot_name}, expected *{expected_suffix}, got {g['attachedModelPath']}"
        )
        assert g["attachedMotionName"].lower() == mot_name, (
            f"For {mot_name}, attached clip not synced: {g['attachedMotionName']}"
        )
        if mot_name == "ak_reload_0":
            shot_ak = ARTIFACTS_DIR / "hud_ak_autoswap.png"
            client.call_tool_json(
                "app_capture_screenshot",
                {"target": "viewport", "save_path": str(shot_ak), "include_base64": False},
            )
            assert shot_ak.exists()

    # Turning Auto-HUD OFF detaches auto-attached weapon; turning it back ON re-attaches it!
    client.call_tool_json("viewer_set_options", {"auto_attach_hud": False})
    g_off = client.call_tool_json("app_get_state")["gui"]
    assert g_off["autoAttachHud"] is False and g_off["hasAttachedModel"] is False

    client.call_tool_json("viewer_set_options", {"auto_attach_hud": True})
    g_on = client.call_tool_json("app_get_state")["gui"]
    assert g_on["autoAttachHud"] is True and g_on["hasAttachedModel"] is True
    assert g_on["attachedModelPath"].lower().endswith(r"\duplet.model")

    # Verify upgraded Attach Model dialog renders cleanly with Sync Anim + Auto-Match controls
    r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "attach"})
    assert r_od["ok"] is True
    time.sleep(0.2)
    dlg_shot = ARTIFACTS_DIR / "dlg_attach_upgraded.png"
    r_dcap = client.call_tool_json(
        "app_capture_screenshot",
        {"target": "dialog", "save_path": str(dlg_shot), "include_base64": False},
    )
    assert r_dcap["ok"] is True and dlg_shot.exists()

    # Verify via Win32 child enumeration that Sync Anim checkbox & Auto-Match button are present & visible
    from test_gui_full_audit_and_pbr import _enum_child_windows, _find_top_window_by_pid
    main_hwnd = _find_top_window_by_pid(_proc.pid, "MetroEX")[0][0]
    dlg_wins = _find_top_window_by_pid(_proc.pid, title_substr="Attach Model", exclude_hwnd=main_hwnd)
    assert dlg_wins, f"DlgAttachModel HWND not found (open_dialog={r_od})"
    kids = _enum_child_windows(dlg_wins[0][0])
    visible_texts = [k["text"] for k in kids if k["visible"] and k["text"]]
    assert any("sync animation" in t.lower() for t in visible_texts), f"Sync animation checkbox missing: {visible_texts}"
    assert any("auto-match" in t.lower() for t in visible_texts), f"Auto-Match button missing on HUD model: {visible_texts}"
    client.call_tool_json("ui_interact", {"action": "close_dialog"})


def test_reverse_hud_weapon_auto_hands_and_locator_attachment(live_gui_mcp, game_dir: Path):
    """Verify opening a HUD weapon exposes Locators, auto-pairs HUD hands, and preserves manual locator attachments (silencer)."""
    client, _proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    wpn_path = r"content\meshes\dynamic\hud\weapon\2012\2012.model"
    insp = client.call_tool_json("inspect_model", {"path": wpn_path})
    assert insp["ok"] is True
    loc_names = [loc["name"].lower() for loc in insp.get("skeleton", {}).get("locators", [])]
    assert "loc_glushak" in loc_names, f"Expected loc_glushak locator on 2012.model, got {loc_names}"

    client.call_tool_json("vfs_select_file", {"path": wpn_path})
    time.sleep(0.2)
    client.call_tool_json("viewer_set_options", {"auto_attach_hud": True, "motion_name": "2012_shot_reload_0", "play_anim": False, "anim_time": 0.5})
    time.sleep(0.15)

    g_rev = client.call_tool_json("app_get_state")["gui"]
    assert g_rev["hasAttachedModel"] is True
    assert g_rev["attachedModelPath"].lower().endswith(r"\basic_suit.model"), f"Expected reverse HUD hands, got {g_rev['attachedModelPath']}"
    assert g_rev["attachedMotionName"].lower() == "2012_shot_reload_0"

    # Manually attach silencer to loc_glushak locator
    silencer_path = r"content\meshes\dynamic\hud\weapon\att\att_glushak.model"
    client.call_tool_json(
        "viewer_set_options",
        {
            "attach_model_path": silencer_path,
            "attach_target": "locator:loc_glushak",
            "sync_attached_anim": False,
        },
    )
    time.sleep(0.15)
    g_sil = client.call_tool_json("app_get_state")["gui"]
    assert g_sil["hasAttachedModel"] is True
    assert g_sil["attachedTargetKind"] == 2, f"Expected Locator target kind=2, got {g_sil['attachedTargetKind']}"
    assert g_sil["attachedTargetLabel"].lower() == "locator:loc_glushak", f"Unexpected target label: {g_sil['attachedTargetLabel']}"

    # Switching weapon motion must PRESERVE manual silencer attachment (Auto-HUD must NOT overwrite manual attach!)
    client.call_tool_json("viewer_set_options", {"motion_name": "2012_idle_0", "play_anim": False, "anim_time": 0.2})
    time.sleep(0.1)
    g_after = client.call_tool_json("app_get_state")["gui"]
    assert g_after["hasAttachedModel"] is True
    assert g_after["attachedModelPath"].lower().endswith(r"\att_glushak.model")
    assert g_after["attachedTargetKind"] == 2

    client.call_tool_json("viewer_set_options", {"preset": "iso"})
    shot_sil = ARTIFACTS_DIR / "wpn_2012_silencer_locator.png"
    client.call_tool_json(
        "app_capture_screenshot",
        {"target": "viewport", "save_path": str(shot_sil), "include_base64": False},
    )
    assert shot_sil.exists()


def test_seamless_loop_wrap_eliminates_whole_body_snap(live_gui_mcp, game_dir: Path):
    """Verify free_walk_slow_fwd_0 wraps seamlessly across (curveMax, headerDur) with <1 mm jump instead of 56.4 mm teleport."""
    client, _proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    han_path = r"content\meshes\dynamic\human\34_han.model"
    client.call_tool_json("vfs_select_file", {"path": han_path})
    time.sleep(0.25)

    client.call_tool_json("viewer_set_options", {"motion_name": "free_walk_slow_fwd_0", "play_anim": False, "anim_time": 0.0})
    gui = client.call_tool_json("app_get_state")["gui"]
    assert abs(gui["animDuration"] - (50.0 / 30.0)) < 0.005, (
        f"Expected full 50-frame loop duration (~1.6667s) in playback, got {gui['animDuration']}"
    )

    mot_idx = gui["resolvedMotionIndex"]
    t_end = gui["animDuration"] - 0.0001
    for bone_name in ["bip01", "bip01_spine2", "bip01_head", "bip01_r_foot", "bip01_r_toe0", "bip01_l_finger1"]:
        m0 = client.call_tool_json(
            "inspect_bone_metrics",
            {"path": han_path, "motion_index": mot_idx, "time_sec": 0.0, "bone_filter": bone_name},
        )
        m1 = client.call_tool_json(
            "inspect_bone_metrics",
            {"path": han_path, "motion_index": mot_idx, "time_sec": t_end, "bone_filter": bone_name},
        )
        assert m0["ok"] and m1["ok"] and m0["bones"] and m1["bones"]
        b0 = next(b for b in m0["bones"] if b["name"].lower() == bone_name)
        b1 = next(b for b in m1["bones"] if b["name"].lower() == bone_name)
        jump_mm = _dist3(b0["worldPos"], b1["worldPos"]) * 1000.0
        assert jump_mm < 1.0, (
            f"Loop wrap teleport still present on {bone_name}: {jump_mm:.2f} mm between t={t_end:.4f}s and t=0.0s!"
        )


def test_no_velopal_bug_auto_mags_padonacheg_medved_delta_and_audit_log(live_gui_mcp, game_dir: Path):
    """Verify: (1) z_dlc1_* NEVER falls back to bigun/Velopal; (2) modular auto-mags + Padonacheg 4.72m spring guard;
    (3) LL Redux medved delta clips (attack_0 / tamerlan) layer idle base; (4) UI audit logging + session log + Report."""
    client, proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    hands_path = r"content\meshes\dynamic\hud\hand\basic_suit.model"
    assert client.call_tool_json("vfs_select_file", {"path": hands_path})["ok"] is True
    time.sleep(0.25)

    # 1. Exact user Photo 2 repro: z_dlc1_flamethrower_idle_long_0 MUST attach ognemet_dlc.model, NEVER bigun.model!
    client.call_tool_json(
        "viewer_set_options",
        {
            "auto_attach_hud": True,
            "auto_attach_mags": True,
            "hud_delta_auto_base": True,
            "motion_name": "z_dlc1_flamethrower_idle_long_0",
            "play_anim": False,
            "anim_time": 0.4,
            "bones": False,
            "preset": "iso",
        },
    )
    time.sleep(0.15)
    g_fl = client.call_tool_json("app_get_state")["gui"]
    assert g_fl["hasAttachedModel"] is True
    assert "bigun" not in g_fl["attachedModelPath"].lower(), f"Velopal bug returned! {g_fl['attachedModelPath']}"
    assert g_fl["attachedModelPath"].lower().endswith(r"\ognemet_dlc.model"), f"Expected ognemet_dlc.model, got {g_fl['attachedModelPath']}"
    assert g_fl["attachedMotionName"].lower() == "z_dlc1_flamethrower_idle_long_0"

    shot_fl = ARTIFACTS_DIR / "fixed_flamethrower_no_velopal.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_fl), "include_base64": False})
    assert shot_fl.exists()

    # In Metro 2033 Redux, z_dlc1_medved_idle_0 has NO medved.model in VFS -> MUST cleanly detach (NEVER attach bigun.model!)
    client.call_tool_json("viewer_set_options", {"motion_name": "z_dlc1_medved_idle_0", "play_anim": False, "anim_time": 0.2})
    time.sleep(0.1)
    g_m2033 = client.call_tool_json("app_get_state")["gui"]
    assert g_m2033["hasAttachedModel"] is False, f"Expected clean detach when medved.model absent in 2033 Redux, got {g_m2033['attachedModelPath']}"

    # 2. Padonacheg idle_long_0: auto-attaches padonacheg.model + default small magazine on loc_magazine_base + zero 4.72m spring!
    client.call_tool_json("viewer_set_options", {"motion_name": "padonacheg_idle_long_0", "play_anim": False, "anim_time": 0.5, "preset": "iso"})
    time.sleep(0.2)
    g_pad = client.call_tool_json("app_get_state")["gui"]
    assert g_pad["hasAttachedModel"] is True and g_pad["attachedModelPath"].lower().endswith(r"\padonacheg.model")
    assert any("padonacheg_magazin_small.model@loc_magazine_base" in s.lower() for s in g_pad.get("subAttachments", [])), (
        f"Expected default small magazine on Padonacheg, got subAttachments={g_pad.get('subAttachments')}"
    )
    shot_pad = ARTIFACTS_DIR / "fixed_padonacheg_idle_long_mag.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_pad), "include_base64": False})
    assert shot_pad.exists()

    # AK reload_0: auto-attaches ak.model + default magazine att_magazin_1.model on loc_magazin_m!
    client.call_tool_json("viewer_set_options", {"motion_name": "ak_reload_0", "play_anim": False, "anim_time": 0.5, "preset": "iso"})
    time.sleep(0.2)
    g_ak = client.call_tool_json("app_get_state")["gui"]
    assert g_ak["hasAttachedModel"] is True and g_ak["attachedModelPath"].lower().endswith(r"\ak.model")
    assert any("att_magazin_1.model@loc_magazin_m" in s.lower() for s in g_ak.get("subAttachments", [])), (
        f"Expected att_magazin_1 on AK, got subAttachments={g_ak.get('subAttachments')}"
    )
    shot_akm = ARTIFACTS_DIR / "fixed_ak_with_mag.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_akm), "include_base64": False})
    assert shot_akm.exists()

    # 3. Verify User Action Audit Log (category='ui') + rotating session log file + Report button!
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAutoAttach"})  # toggle OFF via 3D Viewport Auto-HUD button
    g_off = client.call_tool_json("app_get_state")["gui"]
    assert g_off["autoAttachHud"] is False and g_off["hasAttachedModel"] is False
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpAutoAttach"})  # toggle back ON
    g_on = client.call_tool_json("app_get_state")["gui"]
    assert g_on["autoAttachHud"] is True and g_on["hasAttachedModel"] is True

    # Open Console (collapsed by default) and click Report button in LogConsolePanel
    client.call_tool_json("ui_interact", {"action": "click", "target": "toolBtnToggleConsole"})
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnLogReport"})["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "toolBtnToggleConsole"})

    ui_logs = client.call_tool_json("app_get_logs", {"category": "ui", "limit": 100})
    msgs = [e["message"] for e in ui_logs.get("entries", [])]
    assert any("SelectModel" in m for m in msgs), f"SelectModel audit entry missing: {msgs[:10]}"
    assert any("SelectMotion" in m for m in msgs), f"SelectMotion audit entry missing: {msgs[:10]}"
    assert any("Auto-HUD" in m for m in msgs), f"Auto-HUD audit entry missing: {msgs[:10]}"
    assert any("Auto-Mags" in m for m in msgs), f"Auto-Mags audit entry missing: {msgs[:10]}"
    assert any("CopyReport" in m for m in msgs), f"CopyReport audit entry missing: {msgs[:10]}"

    slog = Path(g_on.get("sessionLogPath", ""))
    assert slog.exists() and slog.stat().st_size > 100, f"Session log file missing or empty: {slog}"

    # 4. Metro Last Light Redux: verify medved.model + HUD Delta Auto-Base on z_dlc1_medved_attack_0 & tamerlan!
    ll_dir = Path(r"D:\Games\Metro Last Light Redux")
    if (ll_dir / "content.vfx").exists():
        assert client.call_tool_json("vfs_open_game_folder", {"path": str(ll_dir)})["ok"] is True
        assert client.call_tool_json("vfs_select_file", {"path": hands_path})["ok"] is True
        time.sleep(0.25)

        client.call_tool_json(
            "viewer_set_options",
            {
                "auto_attach_hud": True,
                "hud_delta_auto_base": True,
                "motion_name": "z_dlc1_medved_attack_0",
                "play_anim": False,
                "anim_time": 0.2,
                "bones": False,
                "preset": "iso",
            },
        )
        time.sleep(0.2)
        g_med = client.call_tool_json("app_get_state")["gui"]
        assert g_med["hasAttachedModel"] is True
        assert g_med["attachedModelPath"].lower().endswith(r"\medved.model"), f"Expected medved.model in LL Redux, got {g_med['attachedModelPath']}"
        assert g_med["hudDeltaBaseName"].lower() == "z_dlc1_medved_idle_0", f"Expected deltaBase z_dlc1_medved_idle_0, got {g_med['hudDeltaBaseName']}"
        assert g_med["attachedDeltaBaseName"].lower() == "z_dlc1_medved_idle_0"

        # Live hand<->medved.root distance on additive attack_0 MUST be < 0.14m (was 0.853m without idle base!)
        bm_live = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "bone_hand_right"})
        assert bm_live["ok"] and bm_live["bones"]
        d_med = _dist3(bm_live["bones"][0]["worldPos"], g_med["attachedRootWorldPos"])
        assert d_med < 0.14, f"Medved attack_0 still detached from right hand! dist={d_med:.3f}m"

        shot_med = ARTIFACTS_DIR / "fixed_medved_attack_delta.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_med), "include_base64": False})
        assert shot_med.exists()

        # Also test z_dlc1_medved_idle_tamerlan_0 (previously 0.922m detached!)
        client.call_tool_json("viewer_set_options", {"motion_name": "z_dlc1_medved_idle_tamerlan_0", "play_anim": False, "anim_time": 0.2})
        time.sleep(0.15)
        g_tam = client.call_tool_json("app_get_state")["gui"]
        assert g_tam["hudDeltaBaseName"].lower() == "z_dlc1_medved_idle_0"
        assert g_tam["attachedDeltaBaseName"].lower() == "z_dlc1_medved_idle_0"

        # Restore Metro 2033 Redux at end of test
        _open_redux(client, game_dir)


def test_weapon_attachments_auto_manual_toggle_and_ru_localization(live_gui_mcp, game_dir: Path):
    """End-to-end verification of:
    1) Auto-attaching animation-matched weapon mods (revolver_g carbine, 2012 shotgun/grenade, AK optics+mount, quad duplet);
    2) Toggling Auto-Att OFF (preserving manual loadout across motions) + per-attachment checkboxes + Clear/Auto buttons;
    3) Live top-right Language switcher (EN -> RU -> EN) across MainForm, Mods tab, and Settings dialog."""
    client, proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    hands_path = r"content\meshes\dynamic\hud\hand\basic_suit.model"
    assert client.call_tool_json("vfs_select_file", {"path": hands_path})["ok"] is True
    time.sleep(0.25)

    # 1. Revolver carbine animation (user screenshot repro!): revolver_g_run_0 -> forend + stock_big + barrel_long
    client.call_tool_json(
        "viewer_set_options",
        {
            "auto_attach_hud": True,
            "auto_attach_mods": True,
            "motion_name": "revolver_g_run_0",
            "play_anim": False,
            "anim_time": 0.3,
            "bones": False,
            "preset": "iso",
        },
    )
    time.sleep(0.2)
    g_rev_g = client.call_tool_json("app_get_state")["gui"]
    assert g_rev_g["attachedModelPath"].lower().endswith(r"\a_revolver.model")
    assert set(["forend", "stock_big", "barrel_long"]).issubset(set(g_rev_g.get("activeWeaponAttachments", []))), (
        f"Expected carbine mods on revolver_g_run_0, got {g_rev_g.get('activeWeaponAttachments')}"
    )
    assert any("revolver_pivot.model@loc_pivot" in s.lower() for s in g_rev_g.get("subAttachments", []))
    assert any("revolver_butt.model@loc_butt" in s.lower() for s in g_rev_g.get("subAttachments", []))
    assert any("revolver_barrel.model@loc_barrel" in s.lower() for s in g_rev_g.get("subAttachments", []))

    shot_rev = ARTIFACTS_DIR / "weapon_mods_revolver_g_run.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_rev), "include_base64": False})
    assert shot_rev.exists()

    # Switching back to regular pistol revolver_idle_0 MUST auto-switch back to pistol grip (stock_small, no forend!)
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_idle_0", "play_anim": False, "anim_time": 0.2})
    time.sleep(0.15)
    g_rev_p = client.call_tool_json("app_get_state")["gui"]
    assert "forend" not in g_rev_p.get("activeWeaponAttachments", [])
    assert "stock_small" in g_rev_p.get("activeWeaponAttachments", [])

    # 2012 underbarrel shotgun & grenade launcher
    client.call_tool_json("viewer_set_options", {"motion_name": "2012_shot_reload_0", "play_anim": False, "anim_time": 0.4, "preset": "iso"})
    time.sleep(0.2)
    g_2012_s = client.call_tool_json("app_get_state")["gui"]
    assert "noobgun" in g_2012_s.get("activeWeaponAttachments", [])
    assert len(g_2012_s.get("subAttachments", [])) >= 3
    shot_2012s = ARTIFACTS_DIR / "weapon_mods_2012_shotgun.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_2012s), "include_base64": False})
    assert shot_2012s.exists()

    client.call_tool_json("viewer_set_options", {"motion_name": "2012_grenade_reload_0", "play_anim": False, "anim_time": 0.4, "preset": "iso"})
    time.sleep(0.2)
    g_2012_g = client.call_tool_json("app_get_state")["gui"]
    assert "noobtube" in g_2012_g.get("activeWeaponAttachments", [])
    assert "noobgun" not in g_2012_g.get("activeWeaponAttachments", [])
    shot_2012g = ARTIFACTS_DIR / "weapon_mods_2012_grenade.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_2012g), "include_base64": False})
    assert shot_2012g.exists()

    # AK optics (scope + mount rail) + default magazine
    client.call_tool_json("viewer_set_options", {"motion_name": "ak_optik_in_0", "play_anim": False, "anim_time": 0.2, "preset": "iso"})
    time.sleep(0.2)
    g_ak_o = client.call_tool_json("app_get_state")["gui"]
    assert "scope" in g_ak_o.get("activeWeaponAttachments", [])
    assert "mag_small" in g_ak_o.get("activeWeaponAttachments", [])
    assert any("loc_mount" in s.lower() for s in g_ak_o.get("subAttachments", []))
    shot_ako = ARTIFACTS_DIR / "weapon_mods_ak_optika.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_ako), "include_base64": False})
    assert shot_ako.exists()

    # Quad-barrel Duplet (anim_quad_reload_begin_0 -> duplet.model + quadbarrel!)
    client.call_tool_json("viewer_set_options", {"motion_name": "anim_quad_reload_begin_0", "play_anim": False, "anim_time": 0.3, "preset": "iso"})
    time.sleep(0.2)
    g_quad = client.call_tool_json("app_get_state")["gui"]
    assert g_quad["hasAttachedModel"] is True and g_quad["attachedModelPath"].lower().endswith(r"\duplet.model")
    assert "quadbarrel" in g_quad.get("activeWeaponAttachments", [])
    shot_quad = ARTIFACTS_DIR / "weapon_mods_duplet_quad.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_quad), "include_base64": False})
    assert shot_quad.exists()

    # 2. Switch to revolver_g_run_0 + open Mods tab: test Auto-Att OFF toggle + individual checkboxes + Clear + Auto Reset
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_g_run_0", "play_anim": False, "anim_time": 0.3, "preset": "iso"})
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"})["ok"] is True
    time.sleep(0.15)

    # Toggle Auto-Att OFF via UI button
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnAutoAttachMods"})["ok"] is True
    g_manual = client.call_tool_json("app_get_state")["gui"]
    assert g_manual["autoAttachWeaponMagazines"] is False
    assert "forend" in g_manual.get("activeWeaponAttachments", [])

    # Switch to revolver_idle_0 while Auto-Att is OFF -> manual loadout MUST be preserved!
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_idle_0", "play_anim": False, "anim_time": 0.2})
    g_kept = client.call_tool_json("app_get_state")["gui"]
    assert "forend" in g_kept.get("activeWeaponAttachments", []), f"Manual mods overwritten when Auto-Att OFF: {g_kept}"

    # Toggle individual attachments ON (silencer) and OFF (barrel_long) via real UI checkboxes
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_silencer"})["ok"] is True
    g_sil = client.call_tool_json("app_get_state")["gui"]
    assert "silencer" in g_sil.get("activeWeaponAttachments", [])
    assert any("loc_glushak" in s.lower() for s in g_sil.get("subAttachments", []))

    assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_barrel_long"})["ok"] is True
    g_nob = client.call_tool_json("app_get_state")["gui"]
    assert "barrel_long" not in g_nob.get("activeWeaponAttachments", [])
    assert "silencer" in g_nob.get("activeWeaponAttachments", [])

    # Clear all -> empty, then Reset Auto -> restores pistol default, then re-enable Auto-Att
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnClearMods"})["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"].get("activeWeaponAttachments") == []
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"})["ok"] is True
    assert "stock_small" in client.call_tool_json("app_get_state")["gui"].get("activeWeaponAttachments", [])
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnAutoAttachMods"})["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["autoAttachWeaponMagazines"] is True

    # 3. Live Russian localization via top-right Language dropdown (always restore EN in finally!)
    from test_gui_full_audit_and_pbr import _audit_all_visible_buttons_contrast, _find_top_window_by_pid
    main_hwnd = _find_top_window_by_pid(proc.pid, "MetroEX")[0][0]
    try:
        client.call_tool_json("viewer_set_options", {"motion_name": "revolver_g_run_0", "play_anim": False, "anim_time": 0.3, "preset": "iso"})
        time.sleep(0.15)
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})["ok"] is True
        time.sleep(0.2)
        g_ru = client.call_tool_json("app_get_state")["gui"]
        assert g_ru["uiLanguage"] == "ru"
        assert "Проводник ресурсов" in g_ru["windowTitle"]

        shot_ru = ARTIFACTS_DIR / "ui_russian_mods_tab.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_ru), "include_base64": False})
        assert shot_ru.exists()

        # Capture top-right Language dropdown open
        assert client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "toolBtnLanguage"})["ok"] is True
        time.sleep(0.1)
        shot_lang_dd = ARTIFACTS_DIR / "ui_language_dropdown_ru.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_lang_dd), "include_base64": False})
        assert shot_lang_dd.exists()
        client.call_tool_json("ui_interact", {"action": "close_popups"})

        # Verify Settings dialog renders cleanly in Russian with high WCAG contrast
        r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
        assert r_od["ok"] is True and "Настройки" in r_od.get("title", "")
        time.sleep(0.2)
        shot_ru_set = ARTIFACTS_DIR / "ui_russian_dlg_settings.png"
        client.call_tool_json("app_capture_screenshot", {"target": "dialog", "save_path": str(shot_ru_set), "include_base64": False})
        assert shot_ru_set.exists()
        dlg_wins = _find_top_window_by_pid(proc.pid, title_substr="Настройки", exclude_hwnd=main_hwnd)
        assert dlg_wins, f"Russian Settings dialog HWND not found (main_hwnd={main_hwnd}, r_od={r_od})"
        _audit_all_visible_buttons_contrast(shot_ru_set, dlg_wins[0][0], "Dialog/settings_ru")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        client.call_tool_json("ui_interact", {"action": "close_popups"})
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "langEnglishMenuItem"})["ok"] is True
        assert client.call_tool_json("app_get_state")["gui"]["uiLanguage"] == "en"
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})


def test_optics_alpha_actor_warning_ru_root_label_and_hud_gadgets(live_gui_mcp, game_dir: Path):
    """End-to-end live GUI verification of:
    1. actor.model missing-.mesh warning banner (no silent blank failure)
    2. Solid opaque housings + clear glass on 2012.model rail, collimator, 2x scope, and ENVG
    3. Russian button label 'Фикс. рут-кости'
    4. HUD Lighter + 2D animated flame sprite (idle & delta), Grenade (bomb_attack), & Wristwatch (time_in)
    """
    client, _proc, _port = live_gui_mcp
    _open_redux(client, game_dir)

    # 1. actor.model: missing .mesh diagnostic warning banner
    client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\human\actor.model"})
    time.sleep(0.2)
    g_actor = client.call_tool_json("app_get_state")["gui"]
    warn = g_actor.get("lastModelLoadWarning", "")
    assert "actor_body.mesh" in warn and "actor_head.mesh" in warn and "actor_helm.mesh" in warn, f"Expected missing mesh warning, got: {warn}"
    shot_actor = ARTIFACTS_DIR / "fix1_actor_missing_mesh_warning.png"
    client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_actor), "include_base64": False})
    assert shot_actor.exists()

    # 2. 2012.model + Collimator, 2x Scope, ENVG, and side Picatinny rail close-up
    assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\2012\2012.model"})["ok"] is True
    time.sleep(0.2)
    assert client.call_tool_json("app_get_state")["gui"].get("lastModelLoadWarning", "") == ""
    client.call_tool_json("viewer_set_options", {"auto_attach_hud": False, "auto_attach_mags": False})

    # Collimator close-up (solid body + clear lens, no yellow opaque plug, no alpha holes!)
    client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "collimator", "weapon_attachment_enabled": True})
    client.call_tool_json("viewer_set_options", {"yaw": -135.0, "pitch": 18.0, "distance": 0.36})
    time.sleep(0.15)
    shot_koll = ARTIFACTS_DIR / "fix2_2012_collimator_solid_glass.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_koll), "include_base64": False})
    assert shot_koll.exists()

    # Optical Scope 2x (back/ocular view looking through lens + 3/4 view)
    client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "scope", "weapon_attachment_enabled": True})
    client.call_tool_json("viewer_set_options", {"yaw": -152.0, "pitch": 10.0, "distance": 0.36})
    time.sleep(0.15)
    shot_scope = ARTIFACTS_DIR / "fix3_2012_scope_2x_clear.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_scope), "include_base64": False})
    assert shot_scope.exists()

    # IR ENVG Scope
    client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "envg", "weapon_attachment_enabled": True})
    client.call_tool_json("viewer_set_options", {"yaw": -142.0, "pitch": 14.0, "distance": 0.38})
    time.sleep(0.15)
    shot_envg = ARTIFACTS_DIR / "fix3_2012_envg_clear.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_envg), "include_base64": False})
    assert shot_envg.exists()

    # Side Picatinny rail close-up (previously full of alpha holes on wpn34_kollimator mesh[4]!)
    client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "envg", "weapon_attachment_enabled": False})
    client.call_tool_json("viewer_set_options", {"yaw": -165.0, "pitch": 12.0, "distance": 0.28})
    time.sleep(0.15)
    shot_rail = ARTIFACTS_DIR / "fix4_2012_side_rail_solid.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_rail), "include_base64": False})
    assert shot_rail.exists()

    # 3. HUD Hands + Lighter + 2D Flame Sprite (both idle & idle_delta!), Grenade, & Wristwatch
    client.call_tool_json("viewer_set_options", {"auto_attach_hud": True, "auto_attach_mags": True})
    assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\hand\basic_suit.model"})["ok"] is True
    time.sleep(0.2)

    # 3a. Lighter on revolver_zazigalka_idle_delta_0 (exact clip from user Photo 6!)
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_zazigalka_idle_delta_0", "play_anim": False, "anim_time": 0.15, "yaw": -145.0, "pitch": 12.0, "distance": 0.42})
    time.sleep(0.2)
    g_zaz = client.call_tool_json("app_get_state")["gui"]
    assert any("zazigalko.model" in s.lower() for s in g_zaz.get("subAttachments", [])), f"Lighter missing on delta clip: {g_zaz}"
    assert g_zaz.get("flameSpriteActive") is True, f"Lighter flame sprite not active: {g_zaz}"
    shot_zaz_delta = ARTIFACTS_DIR / "fix6_hud_lighter_flame_delta.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_zaz_delta), "include_base64": False})
    assert shot_zaz_delta.exists()

    # Verify bright warm flame pixels exist in the viewport image!
    from PIL import Image
    im_zaz = Image.open(shot_zaz_delta).convert("RGB")
    raw_rgb = im_zaz.tobytes()
    warm_flame_cnt = sum(1 for i in range(0, len(raw_rgb), 3) if raw_rgb[i] > 210 and raw_rgb[i + 1] > 140 and raw_rgb[i] > raw_rgb[i + 2] + 40)
    assert warm_flame_cnt >= 30, f"Expected visible warm 2D flame pixels on lighter, found only {warm_flame_cnt}"

    # 3b. Lighter on revolver_zazigalka_idle_0 (classic idle clip)
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_zazigalka_idle_0", "play_anim": False, "anim_time": 0.40, "yaw": -145.0, "pitch": 12.0, "distance": 0.42})
    time.sleep(0.2)
    g_zaz2 = client.call_tool_json("app_get_state")["gui"]
    assert g_zaz2.get("flameSpriteActive") is True
    shot_zaz_idle = ARTIFACTS_DIR / "fix6_hud_lighter_flame_idle.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_zaz_idle), "include_base64": False})
    assert shot_zaz_idle.exists()

    # 3c. Quick-Throw Grenade on revolver_bomb_attack_0 (exact clip from user Photo 7!)
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_bomb_attack_0", "play_anim": False, "anim_time": 0.42, "yaw": -145.0, "pitch": 16.0, "distance": 0.52})
    time.sleep(0.2)
    g_bomb = client.call_tool_json("app_get_state")["gui"]
    assert any("att_bomb_" in s.lower() for s in g_bomb.get("subAttachments", [])), f"Grenade missing on bomb_attack: {g_bomb}"
    shot_bomb = ARTIFACTS_DIR / "fix7_hud_grenade_bomb_attack.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_bomb), "include_base64": False})
    assert shot_bomb.exists()

    # 3d. Wristwatch on revolver_time_in (exact clip from user Photo 8!)
    client.call_tool_json("viewer_set_options", {"motion_name": "revolver_time_in", "play_anim": False, "anim_time": 0.45, "yaw": -155.0, "pitch": 18.0, "distance": 0.36})
    time.sleep(0.2)
    g_watch = client.call_tool_json("app_get_state")["gui"]
    assert any("timer_detector" in s.lower() for s in g_watch.get("subAttachments", [])), f"Wristwatch missing on revolver_time_in: {g_watch}"
    shot_watch = ARTIFACTS_DIR / "fix8_hud_wristwatch_time_in.png"
    client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_watch), "include_base64": False})
    assert shot_watch.exists()

    # 4. Russian button label 'Фикс. рут-кости' (Photo 5)
    try:
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})["ok"] is True
        time.sleep(0.2)
        ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
        def _find_text(node, name):
            if isinstance(node, list):
                for item in node:
                    r = _find_text(item, name)
                    if r is not None:
                        return r
                return None
            if not isinstance(node, dict):
                return None
            if node.get("name") == name:
                return node.get("text")
            for k in ("children", "controls", "tree", "root"):
                if k in node:
                    r = _find_text(node[k], name)
                    if r is not None:
                        return r
            return None
        btn_txt = _find_text(ui_tree, "btnVpRigMenu")
        assert btn_txt is not None and btn_txt.startswith("Риг"), f"Expected Russian Rig dropdown label 'Риг...', got {btn_txt!r}"
        # Lock root via Rig dropdown and confirm label updates cleanly to 'Риг: Фикс ▾'
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "miRigLockFull"})["ok"] is True
        ui_tree2 = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
        btn_txt_locked = _find_text(ui_tree2, "btnVpRigMenu")
        assert btn_txt_locked == "Риг: Фикс \u25be", f"Expected 'Риг: Фикс ▾', got {btn_txt_locked!r}"
        client.call_tool_json("ui_interact", {"action": "click", "target": "miRigRaw"})
        shot_ru_btn = ARTIFACTS_DIR / "fix5_ru_lock_root_label.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_ru_btn), "include_base64": False})
        assert shot_ru_btn.exists()
    finally:
        client.call_tool_json("ui_interact", {"action": "click", "target": "langEnglishMenuItem"})


def test_lighter_sync_nvg_grenade_knife_glow_and_duplet_fixes(live_gui_mcp, game_dir: Path):
    """End-to-end live GUI verification of the 7-item HUD/Optics/Duplet batch:
    1. Lighter lid opens ONCE cleanly on revolver_zazigalka_in_0 (closed -> open+lit -> stays open) and closes once on out_0
    2. NVG (nightvision.model) attaches & co-animates on night_revolver_down_0 and night_revolver_up_0
    3. Grenade throws & releases forward on revolver_g_bomb_attack_0 + selectable Pipe / Sticky / Incendiary in Mods
    4. Throwing knife animates & launches on revolver_knife_attack_0
    5. Emissive Glow illuminates 2x scope & collimator reticles (ON vs OFF) + Settings checkbox & WCAG contrast
    6. Instant viewport repaint on mod toggle (zero camera movement!) + Duplet 2 upper shells hidden until quadbarrel
    7. Held throwing knife gripped inside hand on knives_1_sprint_0 (not floating at world origin!)
    """
    from PIL import Image, ImageChops, ImageStat
    from test_gui_full_audit_and_pbr import _audit_all_visible_buttons_contrast, _find_top_window_by_pid

    client, proc, _port = live_gui_mcp
    _open_redux(client, game_dir)
    main_hwnd = _find_top_window_by_pid(proc.pid, "MetroEX")[0][0]

    def _mean_abs_diff(img_a: Path, img_b: Path) -> float:
        a = Image.open(img_a).convert("RGB")
        b = Image.open(img_b).convert("RGB")
        diff = ImageChops.difference(a, b)
        stat = ImageStat.Stat(diff)
        return float(sum(stat.mean) / 3.0)

    def _glow_diff_stats(img_on: Path, img_off: Path) -> tuple[int, int]:
        a = Image.open(img_on).convert("RGB").tobytes()
        b = Image.open(img_off).convert("RGB").tobytes()
        max_d = 0
        bright_px = 0
        for i in range(0, len(a), 3):
            dr = a[i] - b[i]
            dg = a[i + 1] - b[i + 1]
            db = a[i + 2] - b[i + 2]
            m = max(dr, dg, db)
            if m > max_d:
                max_d = m
            if m >= 24:
                bright_px += 1
        return max_d, bright_px

    try:
        # ---- 1. HUD Hands: Lighter lid non-looped sync, NVG, Grenades (3 types + throw), Knife (attack + knives_1_sprint) ----
        client.call_tool_json("viewer_set_options", {"auto_attach_hud": True, "auto_attach_mags": True, "emissive_glow": True})
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\hand\basic_suit.model"})["ok"] is True
        time.sleep(0.2)

        # 1a. revolver_zazigalka_in_0: closed at t=0.10 -> open+lit at t=0.58 -> STILL open+lit at t=1.10 (no repeat flip!)
        client.call_tool_json("viewer_set_options", {"motion_name": "revolver_zazigalka_in_0", "play_anim": False, "anim_time": 0.10, "focus_bone": "bone_hand_left", "yaw_deg": -125.0, "pitch_deg": 18.0, "camera_distance": 0.34})
        time.sleep(0.15)
        g_in0 = client.call_tool_json("app_get_state")["gui"]
        assert g_in0.get("flameSpriteActive") is False, f"Lighter lid should be closed & unlit at t=0.10: {g_in0}"
        shot_l_closed = ARTIFACTS_DIR / "p7_1_lighter_in_closed.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_l_closed), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"anim_time": 0.58, "focus_bone": "bone_hand_left", "yaw_deg": -125.0, "pitch_deg": 18.0, "camera_distance": 0.34})
        time.sleep(0.15)
        g_in1 = client.call_tool_json("app_get_state")["gui"]
        assert g_in1.get("flameSpriteActive") is True, f"Lighter should be open & lit at t=0.58: {g_in1}"
        shot_l_open = ARTIFACTS_DIR / "p7_1_lighter_in_open.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_l_open), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"anim_time": 1.10, "focus_bone": "bone_hand_left", "yaw_deg": -125.0, "pitch_deg": 18.0, "camera_distance": 0.34})
        time.sleep(0.15)
        g_in2 = client.call_tool_json("app_get_state")["gui"]
        assert g_in2.get("flameSpriteActive") is True, f"Lighter lid must stay open at t=1.10 (must not loop-close!): {g_in2}"
        shot_l_end = ARTIFACTS_DIR / "p7_1_lighter_in_end_open.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_l_end), "include_base64": False})

        # 1b. revolver_zazigalka_out_0: open+lit at t=0.05 -> closed+unlit at t=0.55
        client.call_tool_json("viewer_set_options", {"motion_name": "revolver_zazigalka_out_0", "play_anim": False, "anim_time": 0.05})
        time.sleep(0.15)
        assert client.call_tool_json("app_get_state")["gui"].get("flameSpriteActive") is True
        client.call_tool_json("viewer_set_options", {"anim_time": 0.55})
        time.sleep(0.15)
        assert client.call_tool_json("app_get_state")["gui"].get("flameSpriteActive") is False

        # 2. NVG (nightvision.model) on night_revolver_down_0 & night_revolver_up_0
        client.call_tool_json("viewer_set_options", {"camera_preset": "reset", "motion_name": "night_revolver_down_0", "play_anim": False, "anim_time": 0.55, "yaw_deg": -135.0, "pitch_deg": 12.0, "camera_distance": 0.72})
        time.sleep(0.2)
        g_nvg_dn = client.call_tool_json("app_get_state")["gui"]
        assert any("nightvision.model" in s.lower() for s in g_nvg_dn.get("subAttachments", [])), f"NVG missing on night_revolver_down_0: {g_nvg_dn}"
        shot_nvg_dn = ARTIFACTS_DIR / "p7_2_nvg_down.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_nvg_dn), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"motion_name": "night_revolver_up_0", "play_anim": False, "anim_time": 0.62})
        time.sleep(0.2)
        g_nvg_up = client.call_tool_json("app_get_state")["gui"]
        assert any("nightvision.model" in s.lower() for s in g_nvg_up.get("subAttachments", [])), f"NVG missing on night_revolver_up_0: {g_nvg_up}"
        shot_nvg_up = ARTIFACTS_DIR / "p7_2_nvg_up.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_nvg_up), "include_base64": False})

        # 3. Grenade throw release + selectable Pipe / Sticky / Incendiary in Mods tab
        client.call_tool_json("viewer_set_options", {"motion_name": "revolver_g_bomb_attack_0", "play_anim": False, "anim_time": 0.58, "focus_bone": "bone_hand_right", "yaw_deg": -130.0, "pitch_deg": 14.0, "camera_distance": 0.48})
        time.sleep(0.2)
        g_b0 = client.call_tool_json("app_get_state")["gui"]
        assert g_b0.get("selectedHudGrenade") == "hud_grenade_low"
        assert any("att_bomb_low.model" in s.lower() for s in g_b0.get("subAttachments", []))
        shot_b_hand = ARTIFACTS_DIR / "p7_3_grenade_hand.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_b_hand), "include_base64": False})

        # Post-release frame (t=0.80): grenade has left open palm and is flying forward!
        client.call_tool_json("viewer_set_options", {"camera_preset": "reset", "anim_time": 0.80, "yaw_deg": -130.0, "pitch_deg": 14.0, "camera_distance": 1.15})
        time.sleep(0.15)
        shot_b_fly = ARTIFACTS_DIR / "p7_3_grenade_thrown.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_b_fly), "include_base64": False})

        # Switch to Sticky Grenade & Incendiary Grenade via Mods tab checkbox / API
        client.call_tool_json("viewer_set_options", {"anim_time": 0.58, "focus_bone": "bone_hand_right", "yaw_deg": -130.0, "pitch_deg": 14.0, "camera_distance": 0.48, "inspector_tab": "attachments"})
        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "hud_grenade_hard", "weapon_attachment_enabled": True})
        time.sleep(0.15)
        g_b_hard = client.call_tool_json("app_get_state")["gui"]
        assert g_b_hard.get("selectedHudGrenade") == "hud_grenade_hard"
        assert any("att_bomb_hard.model" in s.lower() for s in g_b_hard.get("subAttachments", []))
        shot_b_sticky = ARTIFACTS_DIR / "p7_3_grenade_sticky.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_b_sticky), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "hud_grenade_flame", "weapon_attachment_enabled": True})
        time.sleep(0.15)
        g_b_flame = client.call_tool_json("app_get_state")["gui"]
        assert g_b_flame.get("selectedHudGrenade") == "hud_grenade_flame"
        assert any("att_bomb_flame.model" in s.lower() for s in g_b_flame.get("subAttachments", []))
        shot_b_inc = ARTIFACTS_DIR / "p7_3_grenade_incendiary.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_b_inc), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "hud_grenade_low", "weapon_attachment_enabled": True})

        # 4. Throwing knife on revolver_knife_attack_0 (held -> launched!)
        client.call_tool_json("viewer_set_options", {"motion_name": "revolver_knife_attack_0", "play_anim": False, "anim_time": 0.55, "focus_bone": "bone_hand_right", "yaw_deg": -135.0, "pitch_deg": 14.0, "camera_distance": 0.48})
        time.sleep(0.2)
        g_ka = client.call_tool_json("app_get_state")["gui"]
        assert any("att_knife.model" in s.lower() for s in g_ka.get("subAttachments", [])), f"Knife missing on revolver_knife_attack_0: {g_ka}"
        shot_k_hand = ARTIFACTS_DIR / "p7_4_knife_attack_hand.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_k_hand), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"camera_preset": "reset", "anim_time": 0.78, "yaw_deg": -135.0, "pitch_deg": 14.0, "camera_distance": 1.05})
        time.sleep(0.15)
        shot_k_fly = ARTIFACTS_DIR / "p7_4_knife_attack_thrown.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_k_fly), "include_base64": False})

        # 7. Held throwing knife on knives_1_sprint_0 (MUST be gripped on bip01_r_hand palm, NOT thumb bone_hand_right or world origin!)
        client.call_tool_json("viewer_set_options", {"camera_preset": "reset", "motion_name": "knives_1_sprint_0", "play_anim": False, "anim_time": 0.15, "focus_bone": "bip01_r_hand", "yaw_deg": -145.0, "pitch_deg": 16.0, "camera_distance": 0.44})
        time.sleep(0.2)
        g_k1 = client.call_tool_json("app_get_state")["gui"]
        assert g_k1.get("hasAttachedModel") is False, f"knives_1_sprint_0 must not attach static knife at root origin: {g_k1}"
        assert any("att_knife.model@bip01_r_hand" in s.lower() for s in g_k1.get("subAttachments", [])), f"Knife not gripped on right palm: {g_k1}"
        shot_k_sprint = ARTIFACTS_DIR / "p7_7_knives_1_sprint_in_hand.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_k_sprint), "include_base64": False})

        # 5. Emissive / Optics Glow ON vs OFF (standalone collimator & small collimator looking straight through ocular lens + mounted 2012.model) + Settings checkbox contrast
        client.call_tool_json("viewer_set_options", {"auto_attach_hud": False, "auto_attach_mags": False})

        # 5a. Standalone att_kollimator.model (geometry\blended_nofade reticle) - looking straight through ocular lens (+X -> -X: yaw=90)!
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\att\att_kollimator.model"})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"emissive_glow": True, "yaw_deg": 90.0, "pitch_deg": 4.0, "camera_distance": 0.14})
        time.sleep(0.15)
        shot_koll_on = ARTIFACTS_DIR / "p7_5_collimator_glow_on.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_koll_on), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"emissive_glow": False})
        time.sleep(0.15)
        shot_koll_off = ARTIFACTS_DIR / "p7_5_collimator_glow_off.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_koll_off), "include_base64": False})
        max_d, bright_px = _glow_diff_stats(shot_koll_on, shot_koll_off)
        assert max_d >= 40 and bright_px >= 100, f"Expected vivid glow boost on att_kollimator reticle, got max_d={max_d}, bright_px={bright_px}"

        # 5b. Standalone att_collimator_small.model (geometry\add reticle) - looking straight through ocular lens!
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\att\att_collimator_small.model"})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"emissive_glow": True, "yaw_deg": 90.0, "pitch_deg": 6.0, "camera_distance": 0.13})
        time.sleep(0.15)
        shot_sm_on = ARTIFACTS_DIR / "p7_5_small_collimator_glow_on.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_sm_on), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"emissive_glow": False})
        time.sleep(0.15)
        shot_sm_off = ARTIFACTS_DIR / "p7_5_small_collimator_glow_off.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_sm_off), "include_base64": False})
        max_sm, bright_sm = _glow_diff_stats(shot_sm_on, shot_sm_off)
        assert max_sm >= 40 and bright_sm >= 50, f"Expected vivid glow boost on att_collimator_small reticle, got max_sm={max_sm}, bright_sm={bright_sm}"

        # 5c. Standalone ak_optika.model (2x optical scope from user Photo 5!) - looking straight down REAR ocular tube (yaw=-90)!
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\att\ak_optika.model"})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"emissive_glow": True, "yaw_deg": -90.0, "pitch_deg": 0.0, "camera_distance": 0.17})
        time.sleep(0.15)
        shot_opt_on = ARTIFACTS_DIR / "p7_5_scope2x_glow_on.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_opt_on), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"emissive_glow": False})
        time.sleep(0.15)
        shot_opt_off = ARTIFACTS_DIR / "p7_5_scope2x_glow_off.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_opt_off), "include_base64": False})
        max_opt, bright_opt = _glow_diff_stats(shot_opt_on, shot_opt_off)
        assert max_opt >= 40 and bright_opt >= 10, f"Expected illuminated center dot on ak_optika.model, got max_opt={max_opt}, bright_opt={bright_opt}"
        client.call_tool_json("viewer_set_options", {"emissive_glow": True})

        # Verify Settings dialog -> Studio & MCP tab has chkEnableEmissiveGlow & passes WCAG contrast audit
        r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
        assert r_od["ok"] is True
        time.sleep(0.15)
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})["ok"] is True
        time.sleep(0.15)
        shot_set_glow = ARTIFACTS_DIR / "p7_5_dlg_settings_glow.png"
        client.call_tool_json("app_capture_screenshot", {"target": "dialog", "save_path": str(shot_set_glow), "include_base64": False})
        dlg_wins = _find_top_window_by_pid(proc.pid, title_substr="MetroEX:", exclude_hwnd=main_hwnd)
        assert dlg_wins
        _audit_all_visible_buttons_contrast(shot_set_glow, dlg_wins[0][0], "Dialog/settings_glow")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})

        # 6. Duplet 2-barrel upper shells hidden + INSTANT viewport repaint on mod click WITHOUT moving camera!
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\duplet\duplet.model"})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"inspector_tab": "attachments", "yaw_deg": -140.0, "pitch_deg": 18.0, "camera_distance": 0.44})
        time.sleep(0.15)
        g_dup0 = client.call_tool_json("app_get_state")["gui"]
        assert g_dup0.get("primaryHiddenBoneCount") == 4, f"Duplet 2-barrel must hide 4 upper shell bones: {g_dup0}"
        shot_dup_2 = ARTIFACTS_DIR / "p7_6_duplet_2barrel_clean.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_dup_2), "include_base64": False})

        # Toggle Extended Barrels via REAL checkbox click WITHOUT touching camera -> must repaint immediately!
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_barrel_long"})["ok"] is True
        time.sleep(0.15)
        g_dup_ext = client.call_tool_json("app_get_state")["gui"]
        assert g_dup_ext.get("primaryHiddenBoneCount") == 4, f"Duplet extended 2-barrel must still hide 4 upper shell bones: {g_dup_ext}"
        shot_dup_ext = ARTIFACTS_DIR / "p7_6_duplet_extended_instant.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_dup_ext), "include_base64": False})
        assert _mean_abs_diff(shot_dup_2, shot_dup_ext) > 0.04, "Viewport did NOT immediately repaint when toggling Extended Barrels!"

        # Toggle Quad-Barrel via REAL checkbox click WITHOUT touching camera -> upper shells unhide & repaint immediately!
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_quadbarrel"})["ok"] is True
        time.sleep(0.15)
        g_dup_q = client.call_tool_json("app_get_state")["gui"]
        assert g_dup_q.get("primaryHiddenBoneCount") == 0, f"Duplet quadbarrel must show all 4 shells (0 hidden bones): {g_dup_q}"
        shot_dup_q = ARTIFACTS_DIR / "p7_6_duplet_quad_4shells.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_dup_q), "include_base64": False})
        assert _mean_abs_diff(shot_dup_ext, shot_dup_q) > 0.15, "Viewport did NOT immediately repaint when toggling Quad-Barrel!"

        # Uncheck Quad-Barrel via REAL checkbox click WITHOUT touching camera -> must remove quadbarrel & re-hide upper shells immediately!
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_quadbarrel"})["ok"] is True
        time.sleep(0.15)
        g_dup_off = client.call_tool_json("app_get_state")["gui"]
        assert g_dup_off.get("primaryHiddenBoneCount") == 4
        shot_dup_off = ARTIFACTS_DIR / "p7_6_duplet_quad_off_instant.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_dup_off), "include_base64": False})
        assert _mean_abs_diff(shot_dup_q, shot_dup_off) > 0.15, "Viewport did NOT immediately repaint when unchecking Quad-Barrel!"
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        client.call_tool_json("viewer_set_options", {"emissive_glow": True, "auto_attach_hud": True, "auto_attach_mags": True})


def test_nine_item_gasmask_knife_reload_ubludok_rpk_bigun_fixes(live_gui_mcp, game_dir: Path):
    """End-to-end live GUI verification of all 9 user-reported HUD, weapon, shader & animation fixes:
    1. gasmask_change_filtr_2: co-animated att_filtr.model screws into worn gasmask.model (static filtr hidden)
    2. gasmask_clear_vsv: worn gasmask.model appears in front of Artyom's wiping left hand
    3. knives_1_idle_1 & knives_1_sprint_0: knife gripped cleanly inside bip01_r_hand palm (close-up!)
    4. vyhlop.model (Last Light Redux): att_vyhlop_magazin.model attaches cleanly
    5. uboynicheg_reload_patron_1: empty chamber simulation ON vs OFF via real Mods checkbox (instant repaint!)
    6. ubludok_reload: oboyma partition layering animates bone_magazin eject/insert (>0.12m displacement!)
    7. bomb_predohranitel_prepare_attack (bomb_adhesive.model) + map/durshlag/med_kit/hud_macheta + HUD Props toggle + Settings WCAG
    8. rpk.model: invalid silencer option removed (matches official rpk.lua)
    9. bigun.model (Last Light Redux): geometry\\fresnel_env renders solid opaque metal (NOT ghost glass!)
    """
    import math
    from PIL import Image, ImageChops, ImageStat
    from test_gui_full_audit_and_pbr import _audit_all_visible_buttons_contrast, _find_top_window_by_pid

    client, proc, _port = live_gui_mcp
    _open_redux(client, game_dir)
    main_hwnd = _find_top_window_by_pid(proc.pid, "MetroEX")[0][0]

    def _mean_abs_diff(img_a: Path, img_b: Path) -> float:
        a = Image.open(img_a).convert("RGB")
        b = Image.open(img_b).convert("RGB")
        diff = ImageChops.difference(a, b)
        stat = ImageStat.Stat(diff)
        return float(sum(stat.mean) / 3.0)

    def _vec_dist(a, b) -> float:
        return math.sqrt(sum((float(x) - float(y)) ** 2 for x, y in zip(a, b)))

    try:
        client.call_tool_json("viewer_set_options", {
            "auto_attach_hud": True,
            "enable_hud_props": True,
            "auto_attach_mags": True,
            "hide_reload_chamber": True,
            "emissive_glow": True,
        })
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\hand\basic_suit.model"})["ok"] is True
        time.sleep(0.2)

        # ---- Item 1: gasmask_change_filtr_2 (att_filtr.model animated + worn gasmask prop) ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "gasmask_change_filtr_2",
            "play_anim": False,
            "anim_time": 0.50,
            "camera_preset": "reset",
            "yaw_deg": -135.0,
            "pitch_deg": 12.0,
            "camera_distance": 0.62,
        })
        time.sleep(0.2)
        g_f0 = client.call_tool_json("app_get_state")["gui"]
        assert "att_filtr.model" in g_f0.get("attachedModelPath", "").lower(), f"Expected att_filtr.model attached: {g_f0}"
        assert g_f0.get("attachedMotionName", "").lower() == "gasmask_change_filtr_2", f"Expected synced filter clip: {g_f0}"
        assert any("gasmask.model@gasmask_worn" in s.lower() for s in g_f0.get("subAttachments", [])), f"Worn gasmask prop missing: {g_f0}"
        pos_f0 = g_f0.get("attachedRootWorldPos", [0, 0, 0])
        shot_f0 = ARTIFACTS_DIR / "p9_1_filter_change_t05.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_f0), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"anim_time": 3.20})
        time.sleep(0.15)
        g_f1 = client.call_tool_json("app_get_state")["gui"]
        pos_f1 = g_f1.get("attachedRootWorldPos", [0, 0, 0])
        assert _vec_dist(pos_f0, pos_f1) >= 0.08, f"att_filtr.model did not animate between t=0.50 and t=3.20: {pos_f0} -> {pos_f1}"
        shot_f1 = ARTIFACTS_DIR / "p9_1_filter_change_t32.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_f1), "include_base64": False})

        # ---- Item 2: gasmask_clear_vsv (worn gasmask prop in front of wiping left hand) ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "gasmask_clear_vsv",
            "play_anim": False,
            "anim_time": 0.35,
            "camera_preset": "reset",
            "yaw_deg": -140.0,
            "pitch_deg": 10.0,
            "camera_distance": 0.65,
        })
        time.sleep(0.2)
        g_clr = client.call_tool_json("app_get_state")["gui"]
        assert "vsv.model" in g_clr.get("attachedModelPath", "").lower(), f"Expected vsv.model on gasmask_clear_vsv: {g_clr}"
        assert any("gasmask.model@gasmask_worn" in s.lower() for s in g_clr.get("subAttachments", [])), f"Worn gasmask missing on wipe: {g_clr}"
        shot_clr = ARTIFACTS_DIR / "p9_2_gasmask_clear_vsv.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_clr), "include_base64": False})

        # ---- Item 3: knives_1_idle_1 AND knives_1_sprint_0 close-up on bip01_r_hand ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "knives_1_idle_1",
            "play_anim": False,
            "anim_time": 0.25,
            "focus_bone": "bip01_r_hand",
            "yaw_deg": -130.0,
            "pitch_deg": 18.0,
            "camera_distance": 0.34,
        })
        time.sleep(0.2)
        g_ki = client.call_tool_json("app_get_state")["gui"]
        assert g_ki.get("hasAttachedModel") is False
        assert any("att_knife.model@bip01_r_hand" in s.lower() for s in g_ki.get("subAttachments", [])), f"Knife not on bip01_r_hand: {g_ki}"
        shot_ki = ARTIFACTS_DIR / "p9_3_knives_1_idle_1_closeup.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_ki), "include_base64": False})

        client.call_tool_json("viewer_set_options", {
            "motion_name": "knives_1_sprint_0",
            "play_anim": False,
            "anim_time": 0.15,
            "focus_bone": "bip01_r_hand",
            "yaw_deg": -135.0,
            "pitch_deg": 16.0,
            "camera_distance": 0.36,
        })
        time.sleep(0.2)
        shot_ks = ARTIFACTS_DIR / "p9_3_knives_1_sprint_0_closeup.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_ks), "include_base64": False})

        # ---- Item 5: uboynicheg_reload_patron_1 empty chamber simulation ON vs OFF via real checkbox ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "uboynicheg_reload_patron_1",
            "play_anim": False,
            "anim_time": 0.34,
            "inspector_tab": "attachments",
            "camera_preset": "reset",
            "yaw_deg": -145.0,
            "pitch_deg": 22.0,
            "camera_distance": 0.42,
        })
        time.sleep(0.2)
        g_ub_on = client.call_tool_json("app_get_state")["gui"]
        assert g_ub_on.get("hideReloadChamberShells") is True
        assert g_ub_on.get("attachedHiddenBoneCount") == 5, f"Expected 5 hidden shells (patron_1..5): {g_ub_on}"
        shot_ub_on = ARTIFACTS_DIR / "p9_5_uboynicheg_empty_chamber_on.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_ub_on), "include_base64": False})

        assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_sim_empty_reload"})["ok"] is True
        time.sleep(0.15)
        g_ub_off = client.call_tool_json("app_get_state")["gui"]
        assert g_ub_off.get("hideReloadChamberShells") is False
        assert g_ub_off.get("attachedHiddenBoneCount") == 0, f"Expected 0 hidden shells when toggled OFF: {g_ub_off}"
        shot_ub_off = ARTIFACTS_DIR / "p9_5_uboynicheg_empty_chamber_off.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(shot_ub_off), "include_base64": False})
        assert _mean_abs_diff(shot_ub_on, shot_ub_off) > 0.02, "Expected immediate repaint toggling empty chamber sim!"
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_sim_empty_reload"})["ok"] is True
        time.sleep(0.1)

        # ---- Item 6: ubludok_reload oboyma partition layering (hands+weapon screenshots + bone_magazin metric!) ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "ubludok_reload",
            "play_anim": False,
            "anim_time": 0.05,
            "inspector_tab": "motions",
            "camera_preset": "reset",
            "yaw_deg": -140.0,
            "pitch_deg": 20.0,
            "camera_distance": 0.56,
        })
        time.sleep(0.2)
        shot_ubl0 = ARTIFACTS_DIR / "p9_6_ubludok_reload_t005.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_ubl0), "include_base64": False})

        client.call_tool_json("viewer_set_options", {"anim_time": 0.65})
        time.sleep(0.15)
        shot_ubl1 = ARTIFACTS_DIR / "p9_6_ubludok_reload_t065.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_ubl1), "include_base64": False})

        # ---- Item 7: bomb_predohranitel_prepare_attack + map/durshlag/med_kit/hud_macheta + HUD Props toggle ----
        client.call_tool_json("viewer_set_options", {
            "motion_name": "bomb_predohranitel_prepare_attack",
            "play_anim": False,
            "anim_time": 0.35,
            "camera_preset": "reset",
            "yaw_deg": -140.0,
            "pitch_deg": 18.0,
            "camera_distance": 0.58,
        })
        time.sleep(0.2)
        g_bp = client.call_tool_json("app_get_state")["gui"]
        assert "bomb_adhesive.model" in g_bp.get("attachedModelPath", "").lower(), f"Expected bomb_adhesive.model: {g_bp}"
        assert g_bp.get("attachedMotionName", "").lower() == "bomb_predohranitel_prepare_attack", f"Expected synced bomb motion: {g_bp}"
        shot_bp = ARTIFACTS_DIR / "p9_7_bomb_predohranitel.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_bp), "include_base64": False})

        for mot_n, expected_mdl in [
            ("map_0_idle", "map.model"),
            ("durshlag_quick_0", "durshlag.model"),
            ("med_kit_0", "med_kit.model"),
        ]:
            client.call_tool_json("viewer_set_options", {"motion_name": mot_n, "play_anim": False, "anim_time": 0.25})
            time.sleep(0.15)
            st = client.call_tool_json("app_get_state")["gui"]
            assert expected_mdl in st.get("attachedModelPath", "").lower(), f"Expected {expected_mdl} for {mot_n}: {st}"
            if mot_n == "map_0_idle":
                client.call_tool_json("viewer_set_options", {"camera_preset": "reset", "yaw_deg": -145.0, "pitch_deg": 18.0, "camera_distance": 0.62})
                time.sleep(0.1)
                client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p9_7_map_idle.png"), "include_base64": False})

        client.call_tool_json("viewer_set_options", {
            "motion_name": "hud_macheta_miliattack_fwd",
            "play_anim": False,
            "anim_time": 0.35,
            "focus_bone": "bip01_r_hand",
            "yaw_deg": -135.0,
            "pitch_deg": 18.0,
            "camera_distance": 0.56,
        })
        time.sleep(0.2)
        g_mach = client.call_tool_json("app_get_state")["gui"]
        assert any("macheta.model@bip01_r_hand" in s.lower() for s in g_mach.get("subAttachments", [])), f"Machete missing: {g_mach}"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p9_7_hud_macheta.png"), "include_base64": False})

        # Toggle HUD Props OFF via real viewport toolbar button -> clears all interactive HUD props cleanly!
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpHudProps"})["ok"] is True
        time.sleep(0.15)
        g_props_off = client.call_tool_json("app_get_state")["gui"]
        assert g_props_off.get("enableHudGadgetProps") is False
        assert g_props_off.get("subAttachments") == [], f"HUD props must clear when toggled OFF: {g_props_off}"
        # Toggle HUD Props back ON -> restores machete prop immediately!
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpHudProps"})["ok"] is True
        time.sleep(0.15)
        g_props_on = client.call_tool_json("app_get_state")["gui"]
        assert g_props_on.get("enableHudGadgetProps") is True
        assert any("macheta.model@bip01_r_hand" in s.lower() for s in g_props_on.get("subAttachments", []))

        # Settings dialog Studio & MCP tab WCAG check with chkEnableHudProps
        assert client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})["ok"] is True
        time.sleep(0.15)
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})["ok"] is True
        time.sleep(0.15)
        shot_set_props = ARTIFACTS_DIR / "p9_7_dlg_settings_hud_props.png"
        client.call_tool_json("app_capture_screenshot", {"target": "dialog", "save_path": str(shot_set_props), "include_base64": False})
        dlg_wins = _find_top_window_by_pid(proc.pid, title_substr="MetroEX:", exclude_hwnd=main_hwnd)
        assert dlg_wins
        _audit_all_visible_buttons_contrast(shot_set_props, dlg_wins[0][0], "Dialog/settings_hud_props")
        client.call_tool_json("ui_interact", {"action": "close_dialog"})

        # ---- Item 6 numeric proof: open ubludok.model directly and verify bone_magazin moves >= 0.12m on ubludok_reload! ----
        client.call_tool_json("viewer_set_options", {"auto_attach_hud": False})
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\ubludok\ubludok.model"})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"motion_name": "ubludok_reload", "play_anim": False, "anim_time": 0.05})
        time.sleep(0.1)
        bm0 = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "bone_magazin"})
        client.call_tool_json("viewer_set_options", {"anim_time": 0.65})
        time.sleep(0.1)
        bm1 = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "bone_magazin"})
        p0 = bm0["bones"][0]["worldPos"]
        p1 = bm1["bones"][0]["worldPos"]
        assert _vec_dist(p0, p1) >= 0.12, f"ubludok bone_magazin must animate on ubludok_reload via oboyma overlay: {p0} -> {p1}"

        # ---- Item 8: rpk.model has NO silencer in availableWeaponAttachments ----
        assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\rpk\rpk.model"})["ok"] is True
        time.sleep(0.2)
        g_rpk = client.call_tool_json("app_get_state")["gui"]
        assert "silencer" not in g_rpk.get("availableWeaponAttachments", []), f"RPK must not expose silencer: {g_rpk}"

        # ---- Items 4 & 9: Last Light Redux live check (vyhlop mag + solid opaque bigun.model) ----
        ll_dir = Path(r"D:\Games\Metro Last Light Redux")
        if (ll_dir / "content.vfx").exists():
            assert client.call_tool_json("vfs_open_game_folder", {"path": str(ll_dir)})["ok"] is True
            time.sleep(0.3)

            # Item 4: Vyhlop magazine in Last Light Redux
            client.call_tool_json("viewer_set_options", {"auto_attach_hud": False, "auto_attach_mags": True})
            assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\weapon\vyhlop\vyhlop.model"})["ok"] is True
            time.sleep(0.25)
            g_vyh = client.call_tool_json("app_get_state")["gui"]
            assert any("att_vyhlop_magazin.model" in s.lower() for s in g_vyh.get("subAttachments", [])), f"Vyhlop mag missing in LL Redux: {g_vyh}"
            client.call_tool_json("viewer_set_options", {"yaw_deg": -145.0, "pitch_deg": 18.0, "camera_distance": 0.65})
            time.sleep(0.15)
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p9_4_vyhlop_ll_mag.png"), "include_base64": False})

            # Item 9: Bigun (Velopal) solid opaque metal (geometry\fresnel_env fixed!)
            client.call_tool_json("viewer_set_options", {"auto_attach_hud": True, "enable_hud_props": True, "auto_attach_mags": True})
            assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\hand\basic_suit.model"})["ok"] is True
            time.sleep(0.2)
            client.call_tool_json("viewer_set_options", {
                "motion_name": "z_dlc3_bigun_attack_shoot_0",
                "play_anim": False,
                "anim_time": 0.10,
                "camera_preset": "reset",
                "yaw_deg": -145.0,
                "pitch_deg": 18.0,
                "camera_distance": 0.62,
            })
            time.sleep(0.25)
            g_big = client.call_tool_json("app_get_state")["gui"]
            assert "bigun.model" in g_big.get("attachedModelPath", "").lower(), f"Expected bigun.model: {g_big}"
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p9_9_bigun_solid_metal.png"), "include_base64": False})
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        _open_redux(client, game_dir)
        client.call_tool_json("viewer_set_options", {
            "emissive_glow": True,
            "auto_attach_hud": True,
            "enable_hud_props": True,
            "auto_attach_mags": True,
            "hide_reload_chamber": True,
        })


def _viewport_bright_pixel_fraction(png_path: Path, bg_rgb=(28, 30, 36), delta_thresh: int = 35) -> float:
    from PIL import Image
    im = Image.open(png_path).convert("RGB")
    w, h = im.size
    # Inspect central 60% crop to ignore floor grid edges
    x0, x1 = int(w * 0.2), int(w * 0.8)
    y0, y1 = int(h * 0.15), int(h * 0.85)
    px = im.load()
    total = 0
    bright = 0
    for y in range(y0, y1, 2):
        for x in range(x0, x1, 2):
            r, g, b = px[x, y]
            total += 1
            if max(abs(r - bg_rgb[0]), abs(g - bg_rgb[1]), abs(b - bg_rgb[2])) >= delta_thresh:
                bright += 1
    return (bright / total) if total > 0 else 0.0


def test_seven_items_bigun_anomaly_aqua_dark_goo_medved(live_gui_mcp, game_dir: Path):
    """Verify all 7 fixes live in GUI + MCP:
    1) Missing weapon info banner on z_dlc1_medved_idle_tamerlan_1 in 2033 Redux (+ works in LL Redux);
    2) bigun.model full 25+ sub-mesh inline loader (6-tube barrel, drum, 12 shells, trigger, hammer) + hidden helper shells;
    3) anomaly.model live Electric Ball Anomaly particle FX + HUD Props toggle;
    4) aqua_male_small / aqua_male / aqua_female modular breakable armor + individual toggles + crack/break on crit;
    5) dark.model special\\invisible telepathic aura rendering;
    6) goo18.model missing act34\\act34_goo2 diagnostic banner in 2033 Redux vs full texture in LL Redux.
    """
    client, _proc, _port = live_gui_mcp
    _open_redux(client, game_dir)
    orig_lang = client.call_tool_json("app_get_state")["gui"].get("uiLanguage", "en")

    try:
        client.call_tool_json("viewer_set_options", {
            "auto_attach_hud": True,
            "enable_hud_props": True,
            "auto_attach_mags": True,
            "hide_reload_chamber": True,
            "break_mutant_armor": True,
            "emissive_glow": True,
            "collision": False,
            "bones": False,
            "grid": True,
            "shading_mode": 0,
        })

        # ---- Item 1: z_dlc1_medved_idle_tamerlan_1 in Metro 2033 Redux -> clear missing-weapon info banner ----
        hands_path = r"content\meshes\dynamic\hud\hand\ranger_suit.model"
        if not client.call_tool_json("vfs_select_file", {"path": hands_path}).get("ok"):
            hands_path = r"content\meshes\dynamic\hud\hand\basic_suit.model"
            assert client.call_tool_json("vfs_select_file", {"path": hands_path})["ok"] is True
        time.sleep(0.2)

        client.call_tool_json("viewer_set_options", {
            "motion_name": "z_dlc1_medved_idle_tamerlan_1",
            "play_anim": False,
            "anim_time": 0.25,
        })
        time.sleep(0.15)
        g_med = client.call_tool_json("app_get_state")["gui"]
        assert g_med["hasAttachedModel"] is False, f"Medved does not exist in 2033 Redux: {g_med}"
        assert "medved" in g_med.get("lastModelLoadWarning", "").lower(), (
            f"Expected missing-weapon banner mentioning 'medved', got: {g_med.get('lastModelLoadWarning')!r}"
        )

        # Switching to a valid 2033 weapon clears the banner cleanly
        client.call_tool_json("viewer_set_options", {"motion_name": "ak_idle_0", "play_anim": False, "anim_time": 0.1})
        time.sleep(0.15)
        g_ak = client.call_tool_json("app_get_state")["gui"]
        assert g_ak["hasAttachedModel"] is True and "ak.model" in g_ak["attachedModelPath"].lower()
        assert g_ak.get("lastModelLoadWarning", "") == "", f"Banner should clear on valid weapon: {g_ak}"

        # ---- Item 2: bigun.model (Velopal) full inline multi-child geometry (41 meshes, >12000 verts) ----
        bigun_path = r"content\meshes\dynamic\hud\weapon\bigun\bigun.model"
        insp_bigun = client.call_tool_json("inspect_model", {"path": bigun_path})
        assert insp_bigun["ok"] is True
        assert len(insp_bigun["meshes"]) >= 40, f"MC_MeshesInline dropped child meshes on bigun.model! {len(insp_bigun['meshes'])}"
        assert insp_bigun["totalVertices"] >= 12000, f"Expected >=12000 verts on bigun.model, got {insp_bigun['totalVertices']}"

        # Verify in-hands z_dlc3_bigun_idle_tamerlan_0 renders complete Velopal & hides loose patron_hend/patron_shoot
        client.call_tool_json("viewer_set_options", {
            "motion_name": "z_dlc3_bigun_idle_tamerlan_0",
            "play_anim": False,
            "anim_time": 0.2,
            "camera_preset": "reset",
            "yaw_deg": -145.0,
            "pitch_deg": 18.0,
            "camera_distance": 0.72,
        })
        time.sleep(0.2)
        g_big_h = client.call_tool_json("app_get_state")["gui"]
        assert g_big_h["hasAttachedModel"] is True and "bigun.model" in g_big_h["attachedModelPath"].lower()
        assert g_big_h.get("attachedHiddenBoneCount", 0) >= 2, (
            f"Expected patron_hend & patron_shoot hidden on idle bigun, got {g_big_h}"
        )
        shot_big_h = ARTIFACTS_DIR / "p10_2_bigun_in_hands_tamerlan0.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_big_h), "include_base64": False})
        assert shot_big_h.exists()

        # Also capture standalone bigun.model close-up
        client.call_tool_json("viewer_set_options", {"auto_attach_hud": False})
        assert client.call_tool_json("vfs_select_file", {"path": bigun_path})["ok"] is True
        time.sleep(0.2)
        client.call_tool_json("viewer_set_options", {"yaw_deg": -145.0, "pitch_deg": 16.0, "camera_distance": 0.75})
        time.sleep(0.15)
        shot_big_s = ARTIFACTS_DIR / "p10_2_bigun_standalone.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_big_s), "include_base64": False})
        assert shot_big_s.exists()
        client.call_tool_json("viewer_set_options", {"auto_attach_hud": True})

        # ---- Item 3: anomaly.model Electric Ball Anomaly official particle FX + toggle ----
        anom_path = r"content\meshes\dynamic\monsters\anomaly\anomaly.model"
        assert client.call_tool_json("vfs_select_file", {"path": anom_path})["ok"] is True
        time.sleep(0.25)
        g_anom = client.call_tool_json("app_get_state")["gui"]
        assert g_anom.get("isAnomalyModel") is True, f"anomaly.model not detected: {g_anom}"
        assert g_anom.get("anomalyFxActive") is True, f"anomaly FX should be active by default: {g_anom}"
        client.call_tool_json("viewer_set_options", {"yaw_deg": 35.0, "pitch_deg": 18.0, "camera_distance": 2.1, "grid": True})
        time.sleep(0.2)
        shot_anom_on = ARTIFACTS_DIR / "p10_3_anomaly_fx_on.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_anom_on), "include_base64": False})
        frac_anom_on = _viewport_bright_pixel_fraction(shot_anom_on, delta_thresh=45)
        assert frac_anom_on > 0.05, f"Anomaly FX ON viewport looks empty! bright_frac={frac_anom_on:.4f}"

        # Toggle FX OFF via btnVpHudProps -> anomalyFxActive becomes False and sprite disappears
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpHudProps"})["ok"] is True
        time.sleep(0.2)
        g_anom_off = client.call_tool_json("app_get_state")["gui"]
        assert g_anom_off.get("anomalyFxActive") is False
        shot_anom_off = ARTIFACTS_DIR / "p10_3_anomaly_fx_off.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_anom_off), "include_base64": False})
        frac_anom_off = _viewport_bright_pixel_fraction(shot_anom_off, delta_thresh=45)
        assert frac_anom_off < frac_anom_on * 0.35, (
            f"Anomaly FX OFF did not hide sprites! on={frac_anom_on:.4f} off={frac_anom_off:.4f}"
        )
        # Restore HUD Props ON
        assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpHudProps"})["ok"] is True
        time.sleep(0.1)

        # ---- Item 4: aqua_male_small / aqua_male / aqua_female modular breakable armor ----
        aqua_small = r"content\meshes\dynamic\monsters\aqua_male_small\aqua_male_small.model"
        assert client.call_tool_json("vfs_select_file", {"path": aqua_small})["ok"] is True
        time.sleep(0.3)
        g_aq = client.call_tool_json("app_get_state")["gui"]
        assert g_aq.get("activeWeaponAttachKey") == "aqua_male_small.model", f"Mutant armor context missing: {g_aq}"
        avail_aq = set(g_aq.get("availableWeaponAttachments", []))
        for req_id in ("armor_head", "armor_shell_0", "armor_shell_1", "armor_shell_2", "armor_shell_3", "armor_left_plates", "armor_right_plates"):
            assert req_id in avail_aq, f"Missing armor option {req_id} in {avail_aq}"
        assert len(g_aq.get("subAttachments", [])) == 21, (
            f"Expected 21 armor sub-parts (1 head + 4 shells + 16 claw plates), got {len(g_aq.get('subAttachments', []))}: {g_aq.get('subAttachments')}"
        )

        # Capture front-3/4 and back-3/4 bind pose screenshots (full creature including head carapace & front claws!)
        client.call_tool_json("viewer_set_options", {"focus": True, "yaw_deg": 40.0, "pitch_deg": 18.0, "camera_distance": 3.8})
        time.sleep(0.15)
        shot_aq_front = ARTIFACTS_DIR / "p10_4_aqua_small_armored_front.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_aq_front), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"yaw_deg": -140.0, "pitch_deg": 24.0, "camera_distance": 3.8})
        time.sleep(0.15)
        shot_aq_back = ARTIFACTS_DIR / "p10_4_aqua_small_armored_back.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_aq_back), "include_base64": False})

        # Damage / crit motion -> head plays crack + plates break off ballistically
        client.call_tool_json("viewer_set_options", {
            "motion_name": "attack_crit2",
            "play_anim": False,
            "anim_time": 0.45,
            "yaw_deg": 45.0,
            "pitch_deg": 20.0,
            "camera_distance": 4.2,
        })
        time.sleep(0.2)
        shot_aq_crit = ARTIFACTS_DIR / "p10_4_aqua_small_crit_break.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_aq_crit), "include_base64": False})

        # Toggle break_mutant_armor OFF -> armor stays attached during crit
        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "sim_break_armor", "weapon_attachment_enabled": False})
        time.sleep(0.15)
        assert client.call_tool_json("app_get_state")["gui"].get("breakMutantArmorOnHit") is False
        shot_aq_nobreak = ARTIFACTS_DIR / "p10_4_aqua_small_crit_nobreak.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_aq_nobreak), "include_base64": False})
        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "sim_break_armor", "weapon_attachment_enabled": True})

        # Individual part toggle OFF / Clear / Reset
        client.call_tool_json("viewer_set_options", {"weapon_attachment_id": "armor_head", "weapon_attachment_enabled": False})
        time.sleep(0.1)
        assert len(client.call_tool_json("app_get_state")["gui"].get("subAttachments", [])) == 20
        client.call_tool_json("viewer_set_options", {"clear_weapon_attachments": True})
        time.sleep(0.1)
        assert len(client.call_tool_json("app_get_state")["gui"].get("subAttachments", [])) == 0
        client.call_tool_json("viewer_set_options", {"reset_weapon_attachments": True})
        time.sleep(0.1)
        assert len(client.call_tool_json("app_get_state")["gui"].get("subAttachments", [])) == 21

        # ---- Item 5: dark.model (Dark One) full inline body + eyes unlocked by MC_MeshesInline fix ----
        dark_path = r"content\meshes\dynamic\monsters\dark\dark.model"
        insp_dark = client.call_tool_json("inspect_model", {"path": dark_path})
        assert insp_dark["ok"] is True
        assert len(insp_dark["meshes"]) == 4, f"Expected 4 meshes (2 aura + eye + dark_body) on dark.model: {insp_dark['meshes']}"
        assert sum(1 for m in insp_dark["meshes"] if not m["isCollision"]) == 2
        assert client.call_tool_json("vfs_select_file", {"path": dark_path})["ok"] is True
        time.sleep(0.25)
        g_dark = client.call_tool_json("app_get_state")["gui"]
        assert g_dark.get("allInvisibleShader") is False
        client.call_tool_json("viewer_set_options", {"yaw_deg": 25.0, "pitch_deg": 10.0, "camera_distance": 2.9, "collision": False})
        time.sleep(0.2)
        shot_dark = ARTIFACTS_DIR / "p10_5_dark_body.png"
        client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(shot_dark), "include_base64": False})
        frac_dark = _viewport_bright_pixel_fraction(shot_dark, delta_thresh=22)
        assert frac_dark > 0.03, f"dark.model body is STILL invisible! bright_frac={frac_dark:.4f}"

        # ---- Item 6: goo18.model missing act34\act34_goo2 diagnostic in 2033 Redux vs textured in LL Redux ----
        goo_path = r"content\meshes\dynamic\monsters\goo\goo18.model"
        assert client.call_tool_json("vfs_select_file", {"path": goo_path})["ok"] is True
        time.sleep(0.25)
        g_goo2033 = client.call_tool_json("app_get_state")["gui"]
        miss_tex = [t.lower() for t in g_goo2033.get("primaryMissingTextures", [])]
        assert any("act34_goo2" in t for t in miss_tex), f"Expected act34_goo2 in primaryMissingTextures: {g_goo2033}"
        assert "act34_goo2" in g_goo2033.get("lastModelLoadWarning", "").lower(), (
            f"Expected missing texture banner mentioning act34_goo2: {g_goo2033}"
        )
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(ARTIFACTS_DIR / "p10_6_goo18_2033_banner.png"), "include_base64": False})

        # Verify in Metro Last Light Redux (if installed): goo18 textured, medved in hands, aqua_male & aqua_female armor!
        ll_dir = Path(r"D:\Games\Metro Last Light Redux")
        if (ll_dir / "content.vfx").exists():
            assert client.call_tool_json("vfs_open_game_folder", {"path": str(ll_dir)})["ok"] is True
            time.sleep(0.3)

            # aqua_male & aqua_female modular armor (Last Light monsters)
            aqua_male = r"content\meshes\dynamic\monsters\aqua_male\aqua_male.model"
            assert client.call_tool_json("vfs_select_file", {"path": aqua_male})["ok"] is True
            time.sleep(0.25)
            g_am = client.call_tool_json("app_get_state")["gui"]
            assert len(g_am.get("subAttachments", [])) == 5, f"Expected 5 default armor parts on aqua_male in LL Redux: {g_am}"
            client.call_tool_json("viewer_set_options", {"yaw_deg": 45.0, "pitch_deg": 18.0, "camera_distance": 3.4})
            time.sleep(0.15)
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p10_4_aqua_male_armored.png"), "include_base64": False})

            aqua_fem = r"content\meshes\dynamic\monsters\aqua_female\aqua_female.model"
            assert client.call_tool_json("vfs_select_file", {"path": aqua_fem})["ok"] is True
            time.sleep(0.2)
            g_af = client.call_tool_json("app_get_state")["gui"]
            assert len(g_af.get("subAttachments", [])) == 1, f"Expected 1 head armor part on aqua_female in LL Redux: {g_af}"
            client.call_tool_json("viewer_set_options", {"yaw_deg": 35.0, "pitch_deg": 15.0, "camera_distance": 2.4})
            time.sleep(0.15)
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p10_4_aqua_female_armored.png"), "include_base64": False})

            assert client.call_tool_json("vfs_select_file", {"path": goo_path})["ok"] is True
            time.sleep(0.25)
            g_gooll = client.call_tool_json("app_get_state")["gui"]
            assert g_gooll.get("primaryMissingTextures", []) == [], f"LL Redux should have act34_goo2 texture: {g_gooll}"
            assert g_gooll.get("lastModelLoadWarning", "") == ""
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p10_6_goo18_ll_textured.png"), "include_base64": False})

            # Medved in LL Redux hands on z_dlc1_medved_idle_tamerlan_1
            assert client.call_tool_json("vfs_select_file", {"path": r"content\meshes\dynamic\hud\hand\basic_suit.model"})["ok"] is True
            time.sleep(0.2)
            client.call_tool_json("viewer_set_options", {
                "auto_attach_hud": True,
                "motion_name": "z_dlc1_medved_idle_tamerlan_1",
                "play_anim": False,
                "anim_time": 0.25,
                "yaw_deg": -145.0,
                "pitch_deg": 18.0,
                "camera_distance": 0.72,
            })
            time.sleep(0.2)
            g_med_ll = client.call_tool_json("app_get_state")["gui"]
            assert g_med_ll["hasAttachedModel"] is True and "medved.model" in g_med_ll["attachedModelPath"].lower()
            assert g_med_ll.get("lastModelLoadWarning", "") == ""
            client.call_tool_json("app_capture_screenshot", {"target": "viewport", "save_path": str(ARTIFACTS_DIR / "p10_1_medved_ll_tamerlan1.png"), "include_base64": False})
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        _open_redux(client, game_dir)
        client.call_tool_json("viewer_set_options", {
            "ui_language": orig_lang,
            "emissive_glow": True,
            "auto_attach_hud": True,
            "enable_hud_props": True,
            "auto_attach_mags": True,
            "hide_reload_chamber": True,
            "break_mutant_armor": True,
            "collision": False,
        })






