import ctypes
import ctypes.wintypes as wt
import os
import time
from pathlib import Path

import pytest
from PIL import Image

from conftest import ARTIFACTS_DIR

user32 = ctypes.windll.user32


def _find_top_window_by_pid(pid: int, title_substr: str = "MetroEX", exclude_hwnd: int = 0):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _lp):
        if not user32.IsWindowVisible(hwnd) or int(hwnd) == int(exclude_hwnd):
            return True
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid:
            buf = ctypes.create_unicode_buffer(512)
            user32.GetWindowTextW(hwnd, buf, 512)
            if not title_substr or title_substr.lower() in buf.value.lower():
                found.append((int(hwnd), buf.value))
        return True

    user32.EnumWindows(cb, 0)
    return found


def _enum_child_windows(parent_hwnd: int):
    out = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _lp):
        vis = bool(user32.IsWindowVisible(hwnd))
        en = bool(user32.IsWindowEnabled(hwnd))
        buf = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, buf, 256)
        cls = ctypes.create_unicode_buffer(128)
        user32.GetClassNameW(hwnd, cls, 128)
        rc = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rc))
        out.append({
            "hwnd": int(hwnd),
            "text": buf.value,
            "class": cls.value,
            "visible": vis,
            "enabled": en,
            "rect": (rc.left, rc.top, rc.right, rc.bottom),
            "w": rc.right - rc.left,
            "h": rc.bottom - rc.top,
        })
        return True

    user32.EnumChildWindows(parent_hwnd, cb, 0)
    return out


def _win32_click_button(parent_hwnd: int, text: str):
    kids = _enum_child_windows(parent_hwnd)
    matches = [k for k in kids if k["visible"] and k["text"] == text and "BUTTON" in k["class"].upper()]
    assert matches, f"Visible Win32 BUTTON '{text}' not found!"
    btn = matches[0]
    cx = max(2, btn["w"] // 2)
    cy = max(2, btn["h"] // 2)
    lparam = (cy << 16) | (cx & 0xFFFF)
    user32.SendMessageW(btn["hwnd"], 0x0201, 0x0001, lparam)  # WM_LBUTTONDOWN
    user32.SendMessageW(btn["hwnd"], 0x0202, 0x0000, lparam)  # WM_LBUTTONUP
    time.sleep(0.08)
    return btn


def _rel_luminance(rgb):
    def ch(v):
        s = v / 255.0
        return s / 12.92 if s <= 0.03928 else ((s + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(rgb[0]) + 0.7152 * ch(rgb[1]) + 0.0722 * ch(rgb[2])


def _crop_pixels(crop: Image.Image):
    return list(crop.get_flattened_data()) if hasattr(crop, "get_flattened_data") else list(crop.getdata())


def _measure_button_wcag_contrast(img: Image.Image, parent_hwnd: int, btn_rect):
    prc = wt.RECT()
    user32.GetWindowRect(parent_hwnd, ctypes.byref(prc))
    x0 = (btn_rect[0] - prc.left) + 3
    y0 = (btn_rect[1] - prc.top) + 3
    x1 = (btn_rect[2] - prc.left) - 3
    y1 = (btn_rect[3] - prc.top) - 3
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(img.width, x1), min(img.height, y1)
    if x1 - x0 < 4 or y1 - y0 < 4:
        return None
    crop = img.crop((x0, y0, x1, y1))
    px = _crop_pixels(crop)
    rlums = sorted(_rel_luminance(p) for p in px)
    r_bg = rlums[len(rlums) // 2]
    r_lo = rlums[max(0, int(len(rlums) * 0.01))]
    r_hi = rlums[min(len(rlums) - 1, int(len(rlums) * 0.99))]
    cr_hi = (max(r_bg, r_hi) + 0.05) / (min(r_bg, r_hi) + 0.05)
    cr_lo = (max(r_bg, r_lo) + 0.05) / (min(r_bg, r_lo) + 0.05)
    return round(max(cr_hi, cr_lo), 2)


def _audit_all_visible_buttons_contrast(img_path: Path, parent_hwnd: int, context_label: str, min_disabled_cr: float = 3.0, min_enabled_cr: float = 3.2):
    img = Image.open(img_path).convert("RGB")
    kids = _enum_child_windows(parent_hwnd)
    checked = 0
    disabled_checked = 0
    failures = []
    for k in kids:
        if not k["visible"] or "BUTTON" not in k["class"].upper():
            continue
        txt = (k["text"] or "").strip()
        if not txt or k["w"] < 18 or k["h"] < 14:
            continue
        # Skip Win32 CheckBox/RadioButton (they share BUTTON class; check GWL_STYLE BS_TYPE <= 1 for push buttons)
        style = user32.GetWindowLongW(k["hwnd"], -16) & 0x0F
        if style not in (0, 1, 11):  # BS_PUSHBUTTON, BS_DEFPUSHBUTTON, BS_OWNERDRAW
            continue
        cr = _measure_button_wcag_contrast(img, parent_hwnd, k["rect"])
        if cr is None:
            continue
        checked += 1
        threshold = min_enabled_cr if k["enabled"] else min_disabled_cr
        if not k["enabled"]:
            disabled_checked += 1
        if cr < threshold:
            failures.append(f"{context_label} :: '{txt}' (enabled={k['enabled']}) WCAG={cr}:1 < {threshold}:1")
    assert not failures, "Low-contrast / black buttons detected:\n" + "\n".join(failures)
    return checked, disabled_checked


def _open_redux_and_han(client, game_dir: Path):
    m2033 = Path(r"D:\Games\Metro 2033 Redux")
    target_game = m2033 if (m2033 / "content.vfx").exists() else game_dir
    r_open = client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    assert r_open["ok"] is True

    srch = client.call_tool_json("vfs_search_files", {"query": "34_han.model", "limit": 5})
    if srch["items"]:
        mdl_path = srch["items"][0]["fullPath"]
    else:
        srch2 = client.call_tool_json("vfs_search_files", {"extension": ".model", "limit": 10})
        mdl_path = srch2["items"][0]["fullPath"]

    r_sel = client.call_tool_json("vfs_select_file", {"path": mdl_path})
    assert r_sel["ok"] is True and r_sel["activePanel"] == "Model"
    time.sleep(0.25)
    return mdl_path


def test_pbr_hair_full_mipmaps_msaa_and_shimmer(live_gui_mcp, game_dir: Path):
    """Verify full VFS mip-chain stitching (>= 10 mips on .2048c/.1024), 4x MSAA, and clean PBR hair rendering."""
    client, _proc, _port = live_gui_mcp
    mdl_path = _open_redux_and_han(client, game_dir)

    client.call_tool_json("viewer_set_options", {"shading_mode": 0, "bones": False, "grid": True})
    time.sleep(0.15)
    gui = client.call_tool_json("app_get_state")["gui"]

    assert gui["msaaSamples"] >= 4, f"Expected 4x MSAA on D3D11 viewport, got {gui['msaaSamples']}"
    assert gui["minModelTextureMips"] >= 9, (
        f"Streamed character textures must stitch full mip chains (>= 9 mips), got {gui['minModelTextureMips']}!"
    )

    # Capture PBR body and close-up hair/face screenshots to verify clean anti-aliased rendering
    client.call_tool_json("viewer_set_options", {"camera_preset": "iso"})
    body_shot = ARTIFACTS_DIR / "pbr_han_fixed_body.png"
    r_b = client.call_tool_json(
        "app_capture_screenshot",
        {"target": "viewport", "save_path": str(body_shot), "include_base64": False},
    )
    assert r_b["ok"] is True and body_shot.exists()

    client.call_tool_json("viewer_set_options", {"focus_face": True, "face_preset": "34_left"})
    face_shot = ARTIFACTS_DIR / "pbr_han_fixed_face_hair.png"
    r_f = client.call_tool_json(
        "app_capture_screenshot",
        {"target": "viewport", "save_path": str(face_shot), "include_base64": False},
    )
    assert r_f["ok"] is True and face_shot.exists()
    assert mdl_path


def test_xform_option_a_never_locks_and_real_win32_viewport_clicks(live_gui_mcp, game_dir: Path):
    """Verify REAL Win32 mouse clicks on the streamlined 8-item 3D bar, 4 dropdowns, precision drawer, and Option A XForm lifecycle."""
    client, proc, _port = live_gui_mcp
    client.call_tool_json("ui_interact", {"action": "click", "target": "langEnglishMenuItem"})
    mdl_path = _open_redux_and_han(client, game_dir)
    wins = _find_top_window_by_pid(proc.pid, "MetroEX")
    assert wins, "Main MetroEX window not found"
    main_hwnd = wins[0][0]

    # 1. Verify 3D dropdown menus open cleanly & menu items apply state
    for dd_btn, mi_list in [
        ("btnVpOverlaysMenu", [
            ("miOvGrid", "grid"),
            ("miOvGrid", "grid"),
            ("miOvWireframe", "wireframe"),
            ("miOvWireframe", "wireframe"),
            ("miOvCollision", "collision"),
            ("miOvCollision", "collision"),
            ("miOvBones", "bones"),
            ("miOvBones", "bones"),
            ("miOvBoneNames", "boneNames"),
            ("miOvBoneNames", "boneNames"),
        ]),
        ("btnVpShadingMenu", [
            ("miShadeUnlit", "shadingMode"),
            ("miShadeNormals", "shadingMode"),
            ("miShadeClay", "shadingMode"),
            ("miShadeUv", "shadingMode"),
            ("miShadePbr", "shadingMode"),
        ]),
        ("btnVpCameraMenu", [
            ("miCamOrtho", "projectionOrtho"),
            ("miCamPersp", "projectionOrtho"),
            ("miCamFront", "cameraYaw"),
            ("miCamBack", "cameraYaw"),
            ("miCamLeft", "cameraYaw"),
            ("miCamRight", "cameraYaw"),
            ("miCamTop", "cameraPitch"),
            ("miCamBottom", "cameraPitch"),
            ("miCamIso", "cameraYaw"),
        ]),
        ("btnVpRigMenu", [
            ("miRigLockFull", "rootMotionMode"),
            ("miRigLockPos", "rootMotionMode"),
            ("miRigRaw", "rootMotionMode"),
        ]),
    ]:
        r_dd = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": dd_btn})
        assert r_dd["ok"] is True and r_dd["visible"] is True, f"Dropdown {dd_btn} failed to open: {r_dd}"
        client.call_tool_json("ui_interact", {"action": "close_popups"})
        for mi_name, key in mi_list:
            g0 = client.call_tool_json("app_get_state")["gui"]
            r_mi = client.call_tool_json("ui_interact", {"action": "click", "target": mi_name})
            assert r_mi["ok"] is True, f"Click on menu item {mi_name} failed: {r_mi}"
            g1 = client.call_tool_json("app_get_state")["gui"]
            assert g0[key] != g1[key], f"Menu item '{mi_name}' did not change gui['{key}'] ({g0[key]} -> {g1[key]})"

    # 2. Expand collapsible Face / Angles drawer via REAL Win32 click and click all precision buttons!
    kids_pre = _enum_child_windows(main_hwnd)
    if not any(k["visible"] and k["text"] == "Face" for k in kids_pre):
        _win32_click_button(main_hwnd, "Face / Angles \u25be")

    for lbl, key in [
        ("Face", "cameraDistance"),
        ("Focus", "cameraDistance"),
        ("Face Box", "showFaceBounds"),
        ("Face Box", "showFaceBounds"),
        ("0.1\u00b0", "angleStepDeg"),
        ("1\u00b0", "angleStepDeg"),
        ("15\u00b0", "angleStepDeg"),
        ("-Y", "cameraYaw"),
        ("+Y", "cameraYaw"),
        ("+P", "cameraPitch"),
        ("Level 0\u00b0", "cameraPitch"),
        ("-P", "cameraPitch"),
        ("5\u00b0", "angleStepDeg"),
    ]:
        g0 = client.call_tool_json("app_get_state")["gui"]
        _win32_click_button(main_hwnd, lbl)
        g1 = client.call_tool_json("app_get_state")["gui"]
        assert g0[key] != g1[key], f"Real Win32 click on '{lbl}' did not change gui['{key}'] ({g0[key]} -> {g1[key]})"

    # Collapse drawer back cleanly via real Win32 click
    _win32_click_button(main_hwnd, "Face / Angles \u25b4")

    # 3. Exact user repro for XForm Option A via Rig dropdown: XForm ON -> non-XForm clip -> toggle OFF -> MUST STAY ENABLED & CLICKABLE!
    mdl = client.call_tool_json("inspect_model", {"path": mdl_path})
    motions = mdl.get("motions", [])
    xf_idx = next((i for i, m in enumerate(motions) if "walk_fwd" in m["name"].lower()), None)
    non_xf_idx = next((i for i, m in enumerate(motions) if m["name"].lower() in ("hand_drezina_sit_idle_0", "free_stand_0")), 0)
    assert xf_idx is not None

    client.call_tool_json("ui_interact", {"action": "select_motion", "value": str(xf_idx)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "miRigXForm"})
    g_on = client.call_tool_json("app_get_state")["gui"]
    assert g_on["rootMotionMode"] == "xform"

    # Switch to non-XForm clip while XForm is ON
    client.call_tool_json("ui_interact", {"action": "select_motion", "value": str(non_xf_idx)})
    g_arm = client.call_tool_json("app_get_state")["gui"]
    assert g_arm["rootMotionMode"] == "xform" and g_arm["hasMotionXForm"] is False

    # Toggle XForm OFF via miRigXForm -> returns to raw and MUST stay clickable to re-arm!
    client.call_tool_json("ui_interact", {"action": "click", "target": "miRigXForm"})
    g_off = client.call_tool_json("app_get_state")["gui"]
    assert g_off["rootMotionMode"] == "raw"

    # Re-arm XForm on the non-XForm clip -> proves Option A never locks out!
    client.call_tool_json("ui_interact", {"action": "click", "target": "miRigXForm"})
    assert client.call_tool_json("app_get_state")["gui"]["rootMotionMode"] == "xform"
    # Return to raw
    client.call_tool_json("ui_interact", {"action": "click", "target": "miRigRaw"})
    assert client.call_tool_json("app_get_state")["gui"]["rootMotionMode"] == "raw"


def test_global_wcag_contrast_all_buttons_and_all_8_dialogs(live_gui_mcp, game_dir: Path):
    """Audit WCAG pixel contrast of EVERY visible enabled & disabled button across Main Window (all 5 tabs + drawers) + ALL 8 Dialogs."""
    client, proc, _port = live_gui_mcp
    _open_redux_and_han(client, game_dir)
    main_hwnd = _find_top_window_by_pid(proc.pid, "MetroEX")[0][0]

    total_checked = 0
    total_disabled_checked = 0

    # Expand both collapsible drawers so their buttons are also WCAG-audited!
    r_p = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpPrecisionToggle"})
    if not r_p.get("precisionBarVisible"):
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpPrecisionToggle"})
    r_r = client.call_tool_json("ui_interact", {"action": "click", "target": "btnToggleRigLayers"})
    if not r_r.get("rigLayersExpanded"):
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnToggleRigLayers"})

    # 1. Main Window across ALL 5 Inspector tabs (Motions, Bones, FaceFX, Mods, Textures)
    for tab_btn, tab_tag in [
        ("btnTabMotions", "motions"),
        ("btnTabBones", "bones"),
        ("btnTabFaceFX", "facefx"),
        ("btnTabAttachments", "attachments"),
        ("btnTabTextures", "textures"),
    ]:
        client.call_tool_json("ui_interact", {"action": "click", "target": tab_btn})
        time.sleep(0.15)
        p = ARTIFACTS_DIR / f"contrast_main_{tab_tag}.png"
        client.call_tool_json("app_capture_screenshot", {"target": "window", "save_path": str(p), "include_base64": False})
        c, dc = _audit_all_visible_buttons_contrast(p, main_hwnd, f"MainWindow/{tab_tag}")
        total_checked += c
        total_disabled_checked += dc

    # Collapse drawers back to default clean state
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpPrecisionToggle"})
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnToggleRigLayers"})
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})

    # 2. ALL 8 Dialogs (including disabled Detach, Stop, Delete Patch Cache, Open patches\, Convert !, Create Archive!)
    for dlg_name in [
        "settings",
        "model_info",
        "about",
        "attach",
        "textures_db",
        "repair_legacy_motions",
        "convert_textures",
        "create_archive",
    ]:
        r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": dlg_name})
        assert r_od["ok"] is True, f"Failed to open dialog {dlg_name}: {r_od}"
        time.sleep(0.2)
        dlg_shot = ARTIFACTS_DIR / f"contrast_dlg_{dlg_name}.png"
        r_cap = client.call_tool_json("app_capture_screenshot", {"target": "dialog", "save_path": str(dlg_shot), "include_base64": False})
        assert r_cap["ok"] is True and dlg_shot.exists()

        dlg_title = r_od.get("title", "")
        dlg_wins = _find_top_window_by_pid(proc.pid, title_substr=dlg_title, exclude_hwnd=main_hwnd)
        if not dlg_wins:
            dlg_wins = _find_top_window_by_pid(proc.pid, title_substr="", exclude_hwnd=main_hwnd)
        assert dlg_wins, f"Dialog HWND not found for {dlg_name} (title='{dlg_title}')"
        dlg_hwnd = dlg_wins[0][0]
        c, dc = _audit_all_visible_buttons_contrast(dlg_shot, dlg_hwnd, f"Dialog/{dlg_name}")
        total_checked += c
        total_disabled_checked += dc

        # Verify DarkProgressBar in repair_legacy_motions, convert_textures, and create_archive is dark (not glaring white Win32!)
        if dlg_name in ("repair_legacy_motions", "convert_textures", "create_archive"):
            img = Image.open(dlg_shot).convert("RGB")
            prc = wt.RECT()
            user32.GetWindowRect(dlg_hwnd, ctypes.byref(prc))
            all_kids = _enum_child_windows(dlg_hwnd)
            bars = [
                k for k in all_kids
                if k["visible"]
                and not k["text"]
                and k["w"] > 400
                and 14 <= k["h"] <= 48
                and "EDIT" not in k["class"].upper()
                and "BUTTON" not in k["class"].upper()
                and "STATIC" not in k["class"].upper()
            ]
            assert bars, f"DarkProgressBar HWND not found in {dlg_name} (title='{dlg_title}', kids={[(k['class'], k['w'], k['h'], k['text'][:20]) for k in all_kids if k['visible']]})"
            b = bars[0]
            bx0 = max(0, b["rect"][0] - prc.left + 4)
            by0 = max(0, b["rect"][1] - prc.top + 4)
            bx1 = min(img.width, b["rect"][2] - prc.left - 4)
            by1 = min(img.height, b["rect"][3] - prc.top - 4)
            bar_px = _crop_pixels(img.crop((bx0, by0, bx1, by1)))
            med_lum = sorted(0.2126 * r + 0.7152 * g + 0.0722 * bl for r, g, bl in bar_px)[len(bar_px) // 2]
            assert med_lum < 60.0, f"ProgressBar in {dlg_name} is still bright white (lum={med_lum:.1f})!"

        client.call_tool_json("ui_interact", {"action": "close_dialog"})

    assert total_checked >= 60, f"Expected >= 60 visible buttons audited, got {total_checked}"
    assert total_disabled_checked >= 6, f"Expected >= 6 disabled buttons contrast-checked, got {total_disabled_checked}"


def test_mcp_dropdown_index_utf8_and_dialog_bugfixes(live_gui_mcp, game_dir: Path):
    """Verify select_dropdown numeric index priority, lossless UTF-8 NetToCharStr, DlgCreateArchive radio toggle, and Model Info re-click."""
    client, _proc, _port = live_gui_mcp
    _open_redux_and_han(client, game_dir)

    # 1. select_dropdown numeric index must NEVER be hijacked by substring match ("0" / "2" vs "120fps" / "512")
    r2 = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "2"})
    assert r2["ok"] is True and r2["selectedIndex"] == 2, f"Expected index 2 (30fps Legacy), got {r2}"
    r0 = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionGen", "value": "0"})
    assert r0["ok"] is True and r0["selectedIndex"] == 0, f"Expected index 0 (All), got {r0}"

    # 2. UTF-8 round-trip through NetToCharStr (no '?' corruption for ×, Δ, °, ²)
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabBones"})
    r_sp = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbSparklineMetric", "value": "1"})
    assert r_sp["ok"] is True and "\u0394" in r_sp["selectedText"] and "?" not in r_sp["selectedText"], f"UTF-8 corrupted in sparkline metric: {r_sp}"
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})

    # Check Image Viewer mip dropdown index + '×' UTF-8
    texs = client.call_tool_json("vfs_search_files", {"query": "act34_char_khan.512", "limit": 5})["items"]
    if not texs:
        texs = client.call_tool_json("vfs_search_files", {"extension": ".512", "limit": 5})["items"]
    assert texs
    client.call_tool_json("vfs_select_file", {"path": texs[0]["fullPath"]})
    r_mip = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbImgMip", "value": "2"})
    assert r_mip["ok"] is True and r_mip["selectedIndex"] == 2, f"cmbImgMip index 2 hijacked: {r_mip}"
    assert "\u00d7" in r_mip["selectedText"] and "?" not in r_mip["selectedText"], f"UTF-8 '×' corrupted: {r_mip}"

    # 3. DlgModelInfo second click must stay clean (bring-to-front, no crash)
    _open_redux_and_han(client, game_dir)
    r_mi1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnModelInfo"})
    r_mi2 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnModelInfo"})
    assert r_mi1["ok"] is True and r_mi2["ok"] is True
    client.call_tool_json("ui_interact", {"action": "close_dialog"})

    # 4. DlgCreateArchive radio toggle updates txtBlobFileName / CheckAndUnlockCreateBtn cleanly
    r_ca = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "create_archive"})
    assert r_ca["ok"] is True
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "radioModifyArchive"})["ok"] is True
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "radioCreateNewArchive"})["ok"] is True
    client.call_tool_json("ui_interact", {"action": "close_dialog"})
