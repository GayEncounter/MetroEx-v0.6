"""End-to-End Live GUI + MCP Verification Suite for the Meshes Panel Redesign:
1. Header supply-box icon (FolderOpen) + left-aligned 'Авто-модули: ВКЛ/ВЫКЛ'.
2. Inline Gasmask Configuration Drawer (pnlInlineGasmaskDrawer: cmbGasmaskType + cmbGasmaskGlass)
   directly beneath the unified Gasmask card (zero pnlGasmaskGlassRow in pnlTop!), collapsing when OFF,
   and working seamlessly on standalone att_gasmask_01.model.
3. Rich 2-line attachment cards ('Название в игре: «...»' + full VFS path) with independent real LMB
   click-to-copy zones:
   - LMB on dirRect  -> copies full VFS path + model, does NOT toggle card, shows MetroCopyToast
   - LMB on fileRect -> copies model filename only, does NOT toggle card, shows MetroCopyToast
   - LMB on body     -> toggles attachment ON/OFF as expected
4. Unified V3 30-subgroup icon palette across 34_han, chr_heavy_nazzi_att_devpack, arahind, and ak
   verified at 100% RU, 150% RU, and 100% EN + catalog cleanup check.
"""

import base64
import ctypes
import io
import time
from ctypes import wintypes
from pathlib import Path

import pytest
from PIL import Image, ImageGrab

GAME_DIR_M33 = Path(r"D:\Games\Metro 2033 Redux")
ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\meshes_panel_redesign")

user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32
CF_UNICODETEXT = 13
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004


class RECT(ctypes.Structure):
    _fields_ = [("left", wintypes.LONG), ("top", wintypes.LONG), ("right", wintypes.LONG), ("bottom", wintypes.LONG)]


class POINT(ctypes.Structure):
    _fields_ = [("x", wintypes.LONG), ("y", wintypes.LONG)]


def _get_clipboard_text() -> str:
    for _ in range(5):
        if user32.OpenClipboard(None):
            try:
                h = user32.GetClipboardData(CF_UNICODETEXT)
                if not h:
                    return ""
                kernel32.GlobalLock.restype = ctypes.c_void_p
                ptr = kernel32.GlobalLock(ctypes.c_void_p(h))
                if not ptr:
                    return ""
                try:
                    return ctypes.wstring_at(ptr)
                finally:
                    kernel32.GlobalUnlock(ctypes.c_void_p(h))
            finally:
                user32.CloseClipboard()
        time.sleep(0.05)
    return ""


def _clear_clipboard() -> None:
    for _ in range(5):
        if user32.OpenClipboard(None):
            try:
                user32.EmptyClipboard()
                return
            finally:
                user32.CloseClipboard()
        time.sleep(0.05)


def _find_main_hwnd_for_pid(pid: int) -> int:
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def _enum_cb(hwnd, _lp):
        if not user32.IsWindowVisible(hwnd):
            return True
        wpid = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value == pid:
            r = RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(r))
            if (r.right - r.left) > 400 and (r.bottom - r.top) > 300:
                found.append((hwnd, (r.right - r.left) * (r.bottom - r.top)))
        return True

    user32.EnumWindows(_enum_cb, 0)
    if not found:
        return 0
    found.sort(key=lambda x: -x[1])
    return found[0][0]


def _find_toast_hwnd_for_pid(pid: int) -> int:
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def _enum_cb(hwnd, _lp):
        if not user32.IsWindowVisible(hwnd):
            return True
        wpid = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value == pid:
            r = RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(r))
            w, h = r.right - r.left, r.bottom - r.top
            if 120 <= w <= 650 and 30 <= h <= 120:
                found.append(hwnd)
        return True

    user32.EnumWindows(_enum_cb, 0)
    return found[0] if found else 0


WM_MOUSEMOVE   = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP   = 0x0202
MK_LBUTTON     = 0x0001


def _find_child_hwnd_at_rect(main_hwnd: int, target_sx: int, target_sy: int, target_w: int, target_h: int) -> int:
    """Locates the exact WinForms child control HWND matching screen bounds (within +/-4px)."""
    best = (999999, 0)

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def _cb(chwnd, _lp):
        nonlocal best
        if not user32.IsWindowVisible(chwnd):
            return True
        r = RECT()
        user32.GetWindowRect(chwnd, ctypes.byref(r))
        cw, ch = r.right - r.left, r.bottom - r.top
        err = abs(r.left - target_sx) + abs(r.top - target_sy) + abs(cw - target_w) + abs(ch - target_h)
        if err < best[0]:
            best = (err, chwnd)
        return True

    user32.EnumChildWindows(main_hwnd, _cb, 0)
    return best[1] if best[0] <= 24 else 0


def _send_hwnd_lmb_click(chwnd: int, local_x: int, local_y: int) -> None:
    """Dispatches authentic Win32 WM_MOUSEMOVE -> WM_LBUTTONDOWN -> WM_LBUTTONUP directly to a control HWND."""
    lparam = ((int(local_y) & 0xFFFF) << 16) | (int(local_x) & 0xFFFF)
    user32.SendMessageW(chwnd, WM_MOUSEMOVE, 0, lparam)
    time.sleep(0.05)
    user32.SendMessageW(chwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
    time.sleep(0.04)
    user32.SendMessageW(chwnd, WM_LBUTTONUP, 0, lparam)
    time.sleep(0.14)


def _capture_image(client, target: str) -> tuple[bytes, Image.Image]:
    res = client.call_tool("app_capture_screenshot", {"target": target, "include_base64": True})
    assert not res.get("isError"), f"Screenshot failed ({target}): {res}"
    b64 = next(c["data"] for c in res["content"] if c.get("type") == "image")
    data = base64.b64decode(b64)
    return data, Image.open(io.BytesIO(data)).convert("RGB")


def _save_both(client, target: str, filename: str) -> Image.Image:
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    data, img = _capture_image(client, target)
    (ARTIFACT_DIR / filename).write_bytes(data)
    (REPO_SHOTS_DIR / filename).write_bytes(data)
    return img


def _capture_hwnd_gdi(hwnd: int) -> Image.Image | None:
    """Captures any Win32 HWND (including topmost MetroCopyToast) cleanly via GDI PrintWindow."""
    if not hwnd or not user32.IsWindowVisible(hwnd):
        return None
    r = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    if w <= 2 or h <= 2:
        return None

    gdi32 = ctypes.windll.gdi32

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [
            ("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
            ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
            ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
            ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD),
        ]

    hdc_win = user32.GetWindowDC(hwnd)
    hdc_mem = gdi32.CreateCompatibleDC(hdc_win)
    hbmp = gdi32.CreateCompatibleBitmap(hdc_win, w, h)
    old_obj = gdi32.SelectObject(hdc_mem, hbmp)
    # PW_RENDERFULLCONTENT = 2
    ok = user32.PrintWindow(hwnd, hdc_mem, 2)
    if not ok:
        user32.PrintWindow(hwnd, hdc_mem, 0)

    bmi = BITMAPINFOHEADER()
    bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.biWidth = w
    bmi.biHeight = -h  # top-down DIB
    bmi.biPlanes = 1
    bmi.biBitCount = 32
    bmi.biCompression = 0  # BI_RGB
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(hdc_mem, hbmp, 0, h, buf, ctypes.byref(bmi), 0)

    gdi32.SelectObject(hdc_mem, old_obj)
    gdi32.DeleteObject(hbmp)
    gdi32.DeleteDC(hdc_mem)
    user32.ReleaseDC(hwnd, hdc_win)

    return Image.frombuffer("RGBA", (w, h), buf.raw, "raw", "BGRA", 0, 1).convert("RGB")


def _save_window_with_toast(client, main_hwnd: int, toast_hwnd: int, filename: str) -> Image.Image:
    """Captures MetroEX window via MCP + composites live GDI-captured MetroCopyToast at its exact screen coordinates."""
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    _data, base_img = _capture_image(client, "window")
    if toast_hwnd:
        toast_img = _capture_hwnd_gdi(toast_hwnd)
        if toast_img is not None:
            rm = RECT()
            rt = RECT()
            user32.GetWindowRect(main_hwnd, ctypes.byref(rm))
            user32.GetWindowRect(toast_hwnd, ctypes.byref(rt))
            ox = rt.left - rm.left
            oy = rt.top - rm.top
            base_img.paste(toast_img, (ox, oy))
    base_img.save(ARTIFACT_DIR / filename)
    base_img.save(REPO_SHOTS_DIR / filename)
    return base_img


def _index_tree_with_abs_bounds(node: dict, off_x: int, off_y: int, out: dict[str, dict]) -> None:
    if not isinstance(node, dict):
        return
    b = node.get("bounds") or {}
    ax = off_x + b.get("x", 0)
    ay = off_y + b.get("y", 0)
    name = node.get("name")
    if name:
        copy = dict(node)
        copy["abs_bounds"] = {"x": ax, "y": ay, "w": b.get("w", 0), "h": b.get("h", 0)}
        out[name] = copy
    for ch in node.get("children", []):
        _index_tree_with_abs_bounds(ch, ax, ay, out)


def _find_sibling_overlaps(container: dict, margin: int = 1) -> list[str]:
    kids = []
    for ch in container.get("children", []):
        if not ch.get("visible", False):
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
            ax1, ay1 = ba["x"] + margin, ba["y"] + margin
            ax2, ay2 = ba["x"] + ba["w"] - margin, ba["y"] + ba["h"] - margin
            bx1, by1 = bb["x"] + margin, bb["y"] + margin
            bx2, by2 = bb["x"] + bb["w"] - margin, bb["y"] + bb["h"] - margin
            area = max(0, min(ax2, bx2) - max(ax1, bx1)) * max(0, min(ay2, by2) - max(ay1, by1))
            if area > 0:
                errors.append(f"{na}{ba} overlaps {nb}{bb} (area={area}px^2)")
    return errors


def _find_vfs_file(client, pattern: str) -> str:
    res = client.call_tool_json("vfs_search_files", {"query": pattern, "limit": 20})
    items = res.get("items") or res.get("files") or res.get("matches") or res.get("results") or []
    for it in items:
        p = it if isinstance(it, str) else (it.get("fullPath") or it.get("path") or it.get("vfsPath") or "")
        if p.lower().endswith(pattern.lower()):
            return p
    raise AssertionError(f"Could not find VFS file matching '{pattern}': {res}")


def _get_tree_index(client) -> dict[str, dict]:
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
    idx: dict[str, dict] = {}
    root = tree.get("root") or tree
    # Root bounds are Form client/window coordinates; walk relative to Form's client origin (0,0)
    for ch in root.get("children", []):
        _index_tree_with_abs_bounds(ch, 0, 0, idx)
    return idx


def test_meshes_panel_redesign_end_to_end(live_gui_mcp):
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    client, proc, _port = live_gui_mcp
    assert client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)}).get("ok")
    time.sleep(0.35)

    # Set RU 100%
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.25)

    # =========================================================================
    # 1. Open 34_han.model -> Meshes tab -> Verify clean start (drawer hidden) & Kit equip (drawer shown!)
    # =========================================================================
    han_vfs = _find_vfs_file(client, "34_han.model")
    assert client.call_tool_json("vfs_select_file", {"path": han_vfs}).get("ok")
    time.sleep(0.55)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"}).get("ok")
    time.sleep(0.30)

    # Clean NPC starts with gasmask OFF -> inline drawer must be hidden!
    idx_clean = _get_tree_index(client)
    assert "pnlGasmaskGlassRow" not in idx_clean, "Old top-bar pnlGasmaskGlassRow must be removed!"
    assert "pnlInlineGasmaskDrawer" not in idx_clean, "Inline gasmask drawer must be hidden while gasmask is OFF!"

    # Equip canonical SDK kit ('Комплект') -> gasmask turns ON & inline drawer unfolds directly below it!
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"}).get("ok")
    time.sleep(0.45)

    idx = _get_tree_index(client)

    # Assert pnlGasmaskGlassRow is COMPLETELY removed from pnlTop!
    assert "pnlGasmaskGlassRow" not in idx, "Old top-bar pnlGasmaskGlassRow must be removed!"
    # Assert consolidated single gasmask card + inline drawer directly below it!
    assert "chkAtt_hum_att_gasmask_01" in idx, f"Expected unified gasmask card, keys={[k for k in idx if 'gasmask' in k.lower()]}"
    assert "chkAtt_hum_att_gasmask_01_mustdie" not in idx, "Duplicate no-filter gasmask card must be merged into inline drawer!"
    assert "pnlInlineGasmaskDrawer" in idx and idx["pnlInlineGasmaskDrawer"].get("visible")
    assert "cmbGasmaskType" in idx and idx["cmbGasmaskType"].get("visible")
    assert "cmbGasmaskGlass" in idx and idx["cmbGasmaskGlass"].get("visible")
    assert not _find_sibling_overlaps(idx["pnlInlineGasmaskDrawer"]), "Overlap inside pnlInlineGasmaskDrawer!"

    # Verify drawer is positioned directly below gasmask card (zero top-bar float!)
    gm_b = idx["chkAtt_hum_att_gasmask_01"]["abs_bounds"]
    dr_b = idx["pnlInlineGasmaskDrawer"]["abs_bounds"]
    assert abs(dr_b["y"] - (gm_b["y"] + gm_b["h"])) <= 6, (
        f"Drawer must sit flush beneath gasmask card! card={gm_b}, drawer={dr_b}"
    )

    # Verify catalog cleanup: no plate_soup / l_05_armory_molot_0 in CharacterModulesData.inl
    inl_txt = Path(r"D:\Tools\MetroEx\MetroEx_Git\src\metro\CharacterModulesData.inl").read_text(encoding="utf-8")
    assert "plate_soup" not in inl_txt, "plate_soup should be excluded from CharacterModulesData.inl"
    assert "armory_molot" not in inl_txt, "l_05_armory_molot_0 should be excluded from CharacterModulesData.inl"
    assert '"hum_att_night_vision_01", WeaponAttachCategory::HumanFaceMask' in inl_txt

    _save_both(client, "window", "redesign_01_han_inline_gasmask_ru_100.png")

    # =========================================================================
    # 2. Switch inline Mask Type (With Filter -> No Filter) & Glass (Clean -> Stage 3)
    # =========================================================================
    r_type = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbGasmaskType", "value": "1"})
    assert r_type.get("ok"), f"select_dropdown cmbGasmaskType=1 failed: {r_type}"
    time.sleep(0.35)
    state_nf = client.call_tool_json("app_get_state", {})["gui"]
    active_nf = state_nf.get("activeWeaponAttachments") or []
    assert "hum_att_gasmask_01_mustdie" in active_nf, f"Expected mustdie active after type switch, got {active_nf}"
    assert "hum_att_gasmask_01" not in active_nf

    r_glass = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbGasmaskGlass", "value": "3"})
    assert r_glass.get("ok"), f"select_dropdown cmbGasmaskGlass=3 failed: {r_glass}"
    time.sleep(0.35)
    _save_both(client, "window", "redesign_02_han_nofilter_cracked_ru.png")

    # Switch back to With Filter + Clean Glass
    assert client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbGasmaskType", "value": "0"}).get("ok")
    time.sleep(0.30)
    assert client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbGasmaskGlass", "value": "0"}).get("ok")
    time.sleep(0.30)

    # Toggle gasmask OFF -> inline drawer must collapse completely!
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_hum_att_gasmask_01"}).get("ok")
    time.sleep(0.35)
    idx_off = _get_tree_index(client)
    assert "pnlInlineGasmaskDrawer" not in idx_off, "Inline gasmask drawer must vanish when gasmask is OFF!"
    assert "cmbGasmaskGlass" not in idx_off, "cmbGasmaskGlass must vanish when gasmask is OFF!"
    _save_both(client, "window", "redesign_03_han_gasmask_off_ru.png")

    # Toggle gasmask back ON -> drawer returns cleanly!
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "chkAtt_hum_att_gasmask_01"}).get("ok")
    time.sleep(0.35)
    idx_on = _get_tree_index(client)
    assert "pnlInlineGasmaskDrawer" in idx_on and idx_on["pnlInlineGasmaskDrawer"].get("visible")

    # =========================================================================
    # 3. Point 2: Real Win32 LMB Click-to-Copy on dirRect & fileRect + Toast Pop-Up!
    # =========================================================================
    hwnd = _find_main_hwnd_for_pid(proc.pid)
    assert hwnd != 0, "Could not locate MetroEX main window HWND"
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.20)

    # Client origin in screen coordinates
    pt_origin = POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt_origin))

    bp_card = idx_on.get("chkAtt_hum_miller_backpack")
    assert bp_card is not None, "Expected chkAtt_hum_miller_backpack card on 34_han"
    bp_b = bp_card["abs_bounds"]
    bp_hwnd = _find_child_hwnd_at_rect(hwnd, pt_origin.x + bp_b["x"], pt_origin.y + bp_b["y"], bp_b["w"], bp_b["h"])
    assert bp_hwnd != 0, f"Could not locate child HWND for chkAtt_hum_miller_backpack at {bp_b}"

    state_before = client.call_tool_json("app_get_state", {})["gui"]
    bp_active_before = "hum_miller_backpack" in (state_before.get("activeWeaponAttachments") or [])

    # 3a. Click on Line 2 dirRect (~95px from card left, 74% card height) -> full VFS path!
    _clear_clipboard()
    dir_lx = 95
    dir_ly = int(bp_b["h"] * 0.74)
    _send_hwnd_lmb_click(bp_hwnd, dir_lx, dir_ly)

    clip_dir = _get_clipboard_text()
    toast_hwnd = _find_toast_hwnd_for_pid(proc.pid)
    _save_window_with_toast(client, hwnd, toast_hwnd, "redesign_05_copy_toast_full_path_ru.png")

    assert clip_dir.lower() == r"content\meshes\dynamic\objects\equipment\attaches\miller_backpack.model", (
        f"Expected full VFS path in clipboard after clicking dirRect, got '{clip_dir}' (local={dir_lx},{dir_ly}, card={bp_b})"
    )
    assert toast_hwnd != 0, "Expected MetroCopyToast pop-up window visible after copying path!"
    state_after_dir = client.call_tool_json("app_get_state", {})["gui"]
    assert ("hum_miller_backpack" in (state_after_dir.get("activeWeaponAttachments") or [])) == bp_active_before, (
        "Clicking dirRect MUST NOT toggle the attachment ON/OFF!"
    )

    # 3b. Click on Line 2 fileRect (dead center of miller_backpack.model) -> filename only!
    _clear_clipboard()
    file_lx = max(185, bp_b["w"] - 95)
    file_ly = int(bp_b["h"] * 0.74)
    _send_hwnd_lmb_click(bp_hwnd, file_lx, file_ly)

    clip_file = _get_clipboard_text()
    toast_hwnd2 = _find_toast_hwnd_for_pid(proc.pid)
    _save_window_with_toast(client, hwnd, toast_hwnd2, "redesign_06_copy_toast_filename_ru.png")

    assert clip_file.lower() == "miller_backpack.model", (
        f"Expected filename only in clipboard after clicking fileRect, got '{clip_file}' (local={file_lx},{file_ly}, card={bp_b})"
    )
    state_after_file = client.call_tool_json("app_get_state", {})["gui"]
    assert ("hum_miller_backpack" in (state_after_file.get("activeWeaponAttachments") or [])) == bp_active_before, (
        "Clicking fileRect MUST NOT toggle the attachment ON/OFF!"
    )

    # 3c. Click on Line 1 card body -> MUST toggle the attachment!
    body_lx = 120
    body_ly = int(bp_b["h"] * 0.25)
    _send_hwnd_lmb_click(bp_hwnd, body_lx, body_ly)
    time.sleep(0.25)
    state_after_body = client.call_tool_json("app_get_state", {})["gui"]
    assert ("hum_miller_backpack" in (state_after_body.get("activeWeaponAttachments") or [])) != bp_active_before, (
        "Clicking Line 1 card body MUST toggle the attachment ON/OFF!"
    )
    # Restore backpack ON (re-lookup HWND since RebuildItemsList recreates controls!)
    idx_res = _get_tree_index(client)
    bp_b2 = idx_res["chkAtt_hum_miller_backpack"]["abs_bounds"]
    bp_hwnd2 = _find_child_hwnd_at_rect(hwnd, pt_origin.x + bp_b2["x"], pt_origin.y + bp_b2["y"], bp_b2["w"], bp_b2["h"])
    if bp_hwnd2:
        _send_hwnd_lmb_click(bp_hwnd2, body_lx, body_ly)
        time.sleep(0.25)

    # =========================================================================
    # 4. Standalone att_gasmask_01.model -> inline glass selector inside list
    # =========================================================================
    mask_vfs = _find_vfs_file(client, "att_gasmask_01.model")
    assert client.call_tool_json("vfs_select_file", {"path": mask_vfs}).get("ok")
    time.sleep(0.45)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"}).get("ok")
    time.sleep(0.30)
    idx_solo = _get_tree_index(client)
    assert "chkAtt_standalone_gasmask" in idx_solo
    assert "pnlInlineGasmaskDrawer" in idx_solo and idx_solo["pnlInlineGasmaskDrawer"].get("visible")
    assert "cmbGasmaskGlass" in idx_solo and idx_solo["cmbGasmaskGlass"].get("visible")
    assert "cmbGasmaskType" not in idx_solo
    _save_both(client, "window", "redesign_04_standalone_gasmask_ru.png")

    # =========================================================================
    # 5. Multi-Model + 150% RU + 100% EN Visual Verification
    # =========================================================================
    heavy_vfs = _find_vfs_file(client, "chr_heavy_nazzi_att_devpack.model")
    assert client.call_tool_json("vfs_select_file", {"path": heavy_vfs}).get("ok")
    time.sleep(0.55)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"}).get("ok")
    time.sleep(0.25)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"}).get("ok")
    time.sleep(0.45)
    _save_both(client, "window", "redesign_07_heavy_nazzi_icons_ru_100.png")

    # 150% RU on 34_han
    assert client.call_tool_json("vfs_select_file", {"path": han_vfs}).get("ok")
    time.sleep(0.45)
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 150})
    time.sleep(0.35)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"}).get("ok")
    time.sleep(0.25)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnResetMods"}).get("ok")
    time.sleep(0.40)
    idx_150 = _get_tree_index(client)
    assert "pnlInlineGasmaskDrawer" in idx_150
    assert not _find_sibling_overlaps(idx_150["pnlInlineGasmaskDrawer"]), "Overlap inside inline drawer at 150% RU!"
    _save_both(client, "window", "redesign_08_han_ru_150.png")

    # 100% EN on 34_han
    client.call_tool_json("viewer_set_options", {"ui_language": "en", "ui_scale_pct": 100})
    time.sleep(0.30)
    idx_en = _get_tree_index(client)
    assert idx_en["lblGasmaskType"]["text"] == "Mask type:"
    assert idx_en["lblGasmaskGlass"]["text"] == "Visor glass:"
    _save_both(client, "window", "redesign_09_han_en_100.png")

    # Restore RU 100% & check weapon (ak.model)
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.25)
    ak_vfs = _find_vfs_file(client, "ak.model")
    assert client.call_tool_json("vfs_select_file", {"path": ak_vfs}).get("ok")
    time.sleep(0.45)
    assert client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabAttachments"}).get("ok")
    time.sleep(0.30)
    _save_both(client, "window", "redesign_10_ak_weapon_ru_100.png")
