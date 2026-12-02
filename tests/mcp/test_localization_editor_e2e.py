"""Comprehensive Live GUI + End-to-End Binary Integrity Suite for MetroEX Multi-Language Localization Editor.

Verifies:
1. Entry points: Explorer Loc chip, LocalizationPanel preview + [Edit (Multi-Lang)...] button,
   Tools -> Localization Editor (Multi-Lang)... and preserved Legacy XML->LNG converter.
2. Language checkboxes (CZ/DE/RU/US) + immediate validation re-sync (no stale [CZ] warnings) +
   search, scope, all 7 status filters, and double-click issue navigation.
3. Every toolbar & inspector edit button: inline grid edit, multiline inspector + Apply/Revert,
   + Row, Duplicate, Delete, + Lang (UA), Copy Column (onlyEmpty + prefix), full Undo/Redo savepoint.
4. Inline Find & Replace bar (Ctrl+H): MatchCase, WholeWord, Regex, Target scope, Prev/Next,
   Replace One, Replace All + Undo.
5. Real Windows Clipboard Excel-grade TSV copy/paste (520 rows x 3 cols with Cyrillic, escaped quotes,
   multiline newlines, 1-step Undo/Redo, 1x1 multi-cell fill, Cut/Clear/Revert).
6. All source formats: TSV (All & Diff-only), CSV UTF-8 BOM (All & Diff-only + Russian ';'-CSV import),
   JSON (All & Diff-only + re-import), Excel 2003 XML (with & without <ss:MetroCharmap>) + MCP converter.
7. Ground-truth binary .lng verification via an INDEPENDENT pure-Python .lng parser (1-byte & 2-byte codes,
   exact LC_CharsTable / LC_StringsTable chunk sizes, all edits/adds/deletes verified, ALL 27,000+ untouched
   vanilla strings bit-for-character intact, _backup_<timestamp> verified, Mod Overlay diff verified,
   and 2-byte Redux SDK stable_jp.lng 3,183-string edit/compile verified).
8. Metro Last Light Redux 10-language smoke edit & independent binary .lng verification.
9. Visual layout & geometry audit at RU/EN 100%, 125%, 150% DPI + Maximized 2560x1440 column stretch
   (zero button overlaps, zero clipping, MainForm bounds preserved, saved screenshots).
"""

import base64
import csv
import ctypes
import io
import json
import struct
import time
import xml.etree.ElementTree as ET
from pathlib import Path

import pytest
from PIL import Image, ImageStat

ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\localization_editor")
GAME_DIR_M33 = Path(r"D:\Games\Metro 2033 Redux")
GAME_DIR_LL = Path(r"D:\Games\Metro Last Light Redux")
SDK_JP_LNG = Path(r"D:\Projects\ReduxSDK\content\localization\2033\stable_jp.lng")
SETTINGS_MEX = Path(r"D:\Tools\MetroEx\MetroEx_Git\_build\settings.mex")


# ============================================================================
# Independent Pure-Python Binary .lng Parser (Ground-Truth Verifier)
# ============================================================================

def parse_lng_binary(path: Path) -> dict:
    """Independently parses a Metro 4A binary .lng file without using MetroEX C++ code.

    Validates:
    - Exact chunk boundaries (chunk 0 header, chunk 1 LC_CharsTable, chunk 2 LC_StringsTable)
    - Chars table invariants (chars[0] == 0, chars[1] == 32)
    - Exact 1-byte (< 224) and 2-byte (>= 224 -> b0*255 + b1 - 0xDE41) decoding with bounds checks
    - Exact consumption of LC_StringsTable chunkSize down to the last byte
    """
    data = path.read_bytes()
    pos = 0
    total = len(data)
    chars_table: list[int] = []
    entries: list[tuple[str, str]] = []
    two_byte_chars = 0
    chunk_sizes: dict[int, int] = {}

    while pos + 8 <= total:
        chunk_id, chunk_size = struct.unpack_from("<II", data, pos)
        pos += 8
        assert pos + chunk_size <= total, (
            f"{path.name}: chunk {chunk_id} declares size={chunk_size}, exceeds EOF (rem={total - pos})"
        )
        chunk_end = pos + chunk_size
        chunk_sizes[chunk_id] = chunk_size

        if chunk_id == 0:
            assert chunk_size == 4, f"{path.name}: chunk 0 expected 4 bytes, got {chunk_size}"
        elif chunk_id == 1:  # LC_CharsTable
            assert chunk_size % 2 == 0, f"{path.name}: LC_CharsTable size {chunk_size} not even"
            count = chunk_size // 2
            chars_table = list(struct.unpack_from(f"<{count}H", data, pos))
            assert count >= 2, f"{path.name}: LC_CharsTable too small ({count})"
            assert chars_table[0] == 0, f"{path.name}: chars_table[0] must be 0, got {chars_table[0]}"
            assert chars_table[1] == 32, f"{path.name}: chars_table[1] must be 32 (' '), got {chars_table[1]}"
        elif chunk_id == 2:  # LC_StringsTable
            assert chars_table, f"{path.name}: LC_StringsTable encountered before LC_CharsTable"
            sub = pos
            while sub < chunk_end:
                z1 = data.index(0, sub, chunk_end)
                key = data[sub:z1].decode("utf-8")
                sub = z1 + 1
                z2 = data.index(0, sub, chunk_end)
                enc = data[sub:z2]
                sub = z2 + 1

                decoded_chars: list[str] = []
                i = 0
                elen = len(enc)
                while i < elen:
                    b0 = enc[i]
                    if b0 < 224:
                        assert b0 < len(chars_table), f"{path.name}: 1-byte idx {b0} OOB (table={len(chars_table)})"
                        decoded_chars.append(chr(chars_table[b0]))
                        i += 1
                    else:
                        assert i + 1 < elen, f"{path.name}: truncated 2-byte sequence in key={key}"
                        b1 = enc[i + 1]
                        idx = b0 * 255 + b1 - 0xDE41
                        assert 0 <= idx < len(chars_table), (
                            f"{path.name}: 2-byte idx {idx} OOB (b0={b0}, b1={b1}, table={len(chars_table)})"
                        )
                        decoded_chars.append(chr(chars_table[idx]))
                        two_byte_chars += 1
                        i += 2
                entries.append((key, "".join(decoded_chars)))
            assert sub == chunk_end, f"{path.name}: LC_StringsTable ended at {sub} != {chunk_end}"

        pos = chunk_end

    assert pos == total, f"{path.name}: trailing unparsed bytes ({total - pos})"
    assert 1 in chunk_sizes and 2 in chunk_sizes, f"{path.name}: missing required chunks {chunk_sizes}"
    return {
        "chars_table": chars_table,
        "entries": entries,
        "two_byte_chars": two_byte_chars,
        "chunk_sizes": chunk_sizes,
        "file_size": total,
    }


# ============================================================================
# Real Windows Clipboard Helpers (Unicode TSV)
# ============================================================================

_user32 = ctypes.windll.user32
_kernel32 = ctypes.windll.kernel32
_CF_UNICODETEXT = 13
_GMEM_MOVEABLE = 0x0002

_kernel32.GlobalAlloc.argtypes = [ctypes.c_uint, ctypes.c_size_t]
_kernel32.GlobalAlloc.restype = ctypes.c_void_p
_kernel32.GlobalLock.argtypes = [ctypes.c_void_p]
_kernel32.GlobalLock.restype = ctypes.c_void_p
_kernel32.GlobalUnlock.argtypes = [ctypes.c_void_p]
_user32.OpenClipboard.argtypes = [ctypes.c_void_p]
_user32.SetClipboardData.argtypes = [ctypes.c_uint, ctypes.c_void_p]
_user32.SetClipboardData.restype = ctypes.c_void_p
_user32.GetClipboardData.argtypes = [ctypes.c_uint]
_user32.GetClipboardData.restype = ctypes.c_void_p


def set_windows_clipboard_text(text: str) -> None:
    raw = (text + "\0").encode("utf-16-le")
    for _ in range(10):
        if _user32.OpenClipboard(None):
            break
        time.sleep(0.05)
    else:
        raise RuntimeError("Could not open Windows clipboard for writing")
    try:
        _user32.EmptyClipboard()
        hmem = _kernel32.GlobalAlloc(_GMEM_MOVEABLE, len(raw))
        ptr = _kernel32.GlobalLock(hmem)
        ctypes.memmove(ptr, raw, len(raw))
        _kernel32.GlobalUnlock(hmem)
        res = _user32.SetClipboardData(_CF_UNICODETEXT, hmem)
        if not res:
            raise RuntimeError("SetClipboardData failed")
    finally:
        _user32.CloseClipboard()


def get_windows_clipboard_text() -> str:
    for _ in range(10):
        if _user32.OpenClipboard(None):
            break
        time.sleep(0.05)
    else:
        raise RuntimeError("Could not open Windows clipboard for reading")
    try:
        h = _user32.GetClipboardData(_CF_UNICODETEXT)
        if not h:
            return ""
        ptr = _kernel32.GlobalLock(h)
        try:
            return ctypes.wstring_at(ptr)
        finally:
            _kernel32.GlobalUnlock(h)
    finally:
        _user32.CloseClipboard()


# ============================================================================
# Shared Test Helpers
# ============================================================================

def _loc_cmd(client, cmd: str, value: str = "") -> dict:
    return client.call_tool_json("ui_interact", {"action": "loc_editor", "target": cmd, "value": value})


def _click(client, target: str) -> dict:
    return client.call_tool_json("ui_interact", {"action": "click", "target": target})


def _select_dd(client, target: str, value: str) -> dict:
    return client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": target, "value": value})


def _index_tree(node: dict, out: dict[str, dict]) -> None:
    if not isinstance(node, dict):
        return
    name = node.get("name")
    if name:
        out[name] = node
    for ch in node.get("children", []):
        _index_tree(ch, out)


def _get_dialog_tree(client) -> tuple[dict, dict[str, dict]]:
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
    dlg = tree.get("activeDialog")
    assert dlg is not None, f"activeDialog missing in tree keys={list(tree.keys())}"
    idx: dict[str, dict] = {}
    _index_tree(dlg, idx)
    return dlg, idx


def _save_shot(client, target: str, filename: str) -> Image.Image:
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    res = client.call_tool("app_capture_screenshot", {"target": target, "include_base64": True})
    assert not res.get("isError"), f"Screenshot failed ({target}): {res}"
    b64 = next(c["data"] for c in res["content"] if c.get("type") == "image")
    data = base64.b64decode(b64)
    img = Image.open(io.BytesIO(data)).convert("RGB")
    stat = ImageStat.Stat(img)
    assert max(stat.stddev) > 3.0, f"Screenshot {filename} appears blank (stddev={stat.stddev})"
    (ARTIFACT_DIR / filename).write_bytes(data)
    (REPO_SHOTS_DIR / filename).write_bytes(data)
    return img


def _assert_no_overlap_or_clip(parent_node: dict, child_names: list[str], idx: dict[str, dict], label: str) -> None:
    pb = parent_node.get("bounds") or {}
    pw, ph = pb.get("w", 0), pb.get("h", 0)
    assert pw >= 200 and ph >= 24, f"[{label}] Parent {parent_node.get('name')} too small: {pb}"

    boxes: list[tuple[str, dict]] = []
    for name in child_names:
        n = idx.get(name)
        if not n or not n.get("visible", False):
            continue
        b = n.get("bounds") or {}
        assert b.get("w", 0) >= 18 and b.get("h", 0) >= 16, f"[{label}] Tiny control {name}: {b}"
        assert b["x"] >= 0 and b["y"] >= 0, f"[{label}] Negative coords on {name}: {b}"
        assert b["x"] + b["w"] <= pw + 2, f"[{label}] Right clip on {name} ({b}) vs parent w={pw}"
        assert b["y"] + b["h"] <= ph + 2, f"[{label}] Bottom clip on {name} ({b}) vs parent h={ph}"
        boxes.append((name, b))

    for i in range(len(boxes)):
        n1, b1 = boxes[i]
        for j in range(i + 1, len(boxes)):
            n2, b2 = boxes[j]
            ox = max(0, min(b1["x"] + b1["w"], b2["x"] + b2["w"]) - max(b1["x"], b2["x"]))
            oy = max(0, min(b1["y"] + b1["h"], b2["y"] + b2["h"]) - max(b1["y"], b2["y"]))
            assert ox * oy == 0, f"[{label}] Control overlap between {n1} {b1} and {n2} {b2}"


@pytest.fixture(scope="module")
def loc_gui_session(live_gui_mcp):
    """Opens Metro 2033 Redux once for the module and cleanly restores settings.mex afterwards."""
    client, proc, port = live_gui_mcp
    if not (GAME_DIR_M33 / "content.vfx").exists():
        pytest.skip(f"Metro 2033 Redux not found: {GAME_DIR_M33}")

    orig_settings = SETTINGS_MEX.read_bytes() if SETTINGS_MEX.exists() else None
    opened = client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert opened.get("ok") is True, f"Failed to open Metro 2033 Redux: {opened}"
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.3)

    yield client

    try:
        client.call_tool("ui_interact", {"action": "close_dialog"})
        client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    except Exception:
        pass
    if orig_settings is not None:
        SETTINGS_MEX.write_bytes(orig_settings)


# ============================================================================
# Test 1: Entry Points & LocalizationPanel Bridge
# ============================================================================

def test_01_entry_points_and_panel_bridge(loc_gui_session):
    client = loc_gui_session

    # 1. Explorer Loc chip filters down to .lng files
    _click(client, "btnChipLoc")
    time.sleep(0.2)
    sel = client.call_tool_json("vfs_select_file", {"path": r"content\localization\stable_cz.lng"})
    assert sel["ok"] is True and sel["activePanel"] == "Localization"

    # 2. Verify LocalizationPanel search + scope + sort work on stable_cz.lng
    flt = client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtLocSearch", "value": "artyom"})
    assert flt["ok"] is True
    assert flt["totalCount"] > 27000 and flt["filteredCount"] > 0
    _click(client, "btnLocClear")

    # 3. Click real accent button [Редактор (Multi-Lang)...] on LocalizationPanel!
    r_btn = _click(client, "btnLocOpenEditor")
    assert r_btn["ok"] is True
    time.sleep(0.6)

    st = _loc_cmd(client, "get_state")
    assert st["ok"] is True
    assert st["totalRows"] > 27000
    assert st["languages"] == 10
    vis_codes = {lc["code"] for lc in st["langCols"] if lc["visible"]}
    assert {"ru", "us", "cz"}.issubset(vis_codes), f"Expected CZ focused from stable_cz.lng, got {vis_codes}"
    assert st["activeCell"]["valid"] is True and st["activeCell"]["wsCol"] >= 1, (
        f"Inspector/activeCell must be populated on open: {st['activeCell']}"
    )
    assert st["inspectorReadOnly"] is False

    # Close and verify entry via Tools -> localizationEditorToolStripMenuItem + Legacy converter preserved
    client.call_tool_json("ui_interact", {"action": "close_dialog"})
    dd = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "toolStripSplitButton1"})
    assert dd["ok"] is True and dd["itemCount"] >= 8
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    r_menu = _click(client, "localizationEditorToolStripMenuItem")
    assert r_menu["ok"] is True
    time.sleep(0.6)
    st2 = _loc_cmd(client, "get_state")
    assert st2["ok"] is True and st2["totalRows"] > 27000
    assert st2["activeCell"]["valid"] is True and st2["inspectorText"] != ""


# ============================================================================
# Test 2: Language Checkboxes, Validation Re-Sync (Screenshot 1 Fix), Filters, Issue Jump
# ============================================================================

def test_02_language_toggles_filters_and_validation_sync(loc_gui_session):
    client = loc_gui_session
    # Reopen from stable_cz.lng via btnLocOpenEditor so CZ is enabled with ~2000 warnings
    client.call_tool_json("ui_interact", {"action": "close_dialog"})
    client.call_tool_json("vfs_select_file", {"path": r"content\localization\stable_cz.lng"})
    _click(client, "btnLocOpenEditor")
    time.sleep(0.5)

    st_with_cz = _loc_cmd(client, "get_state")
    assert st_with_cz["warnings"] > 1000, f"Expected CZ untranslated warnings > 1000, got {st_with_cz['warnings']}"

    # Uncheck CZ checkbox directly via real CheckBox click -> MUST immediately clear CZ warnings & keep inspector active!
    t0 = time.perf_counter()
    _click(client, "chkLang_cz")
    elapsed_ms = (time.perf_counter() - t0) * 1000.0
    assert elapsed_ms < 2500.0, f"Language toggle on 27k rows took too long: {elapsed_ms:.1f}ms"

    st_no_cz = _loc_cmd(client, "get_state")
    vis_codes = {lc["code"] for lc in st_no_cz["langCols"] if lc["visible"]}
    assert "cz" not in vis_codes
    assert st_no_cz["warnings"] < st_with_cz["warnings"] - 500, (
        f"Stale [CZ] warnings were NOT cleared on checkbox toggle! before={st_with_cz['warnings']} after={st_no_cz['warnings']}"
    )
    assert st_no_cz["activeCell"]["valid"] is True and st_no_cz["activeCell"]["wsCol"] >= 1, (
        f"Active cell inspector went blank after hiding active CZ column: {st_no_cz['activeCell']}"
    )
    assert st_no_cz["inspectorReadOnly"] is False

    # Toggle DE on then off cleanly
    _click(client, "chkLang_de")
    st_de = _loc_cmd(client, "get_state")
    assert any(lc["code"] == "de" and lc["visible"] for lc in st_de["langCols"])
    _click(client, "chkLang_de")

    # Search filter + Clear button + Search Scope (Key only / Text only / Key + Text)
    st_q = _loc_cmd(client, "set_text", "txtSearch|ps4_speaker_volume")
    assert st_q["filteredRows"] == 1
    assert st_q["topRows"][0]["key"] == "ps4_speaker_volume"

    # Switch scope to Text only -> key name 'ps4_speaker_volume' should not match text
    _select_dd(client, "cmbSearchScope", "2")
    st_txt_only = _loc_cmd(client, "get_state")
    assert st_txt_only["filteredRows"] == 0
    _select_dd(client, "cmbSearchScope", "1")  # Key only -> matches again
    assert _loc_cmd(client, "get_state")["filteredRows"] == 1
    _select_dd(client, "cmbSearchScope", "0")  # Key + Text

    # Click real Clear Search button (×)
    _click(client, "btnClearSearch")
    time.sleep(0.25)  # debounce timer 120ms
    assert _loc_cmd(client, "get_state")["filteredRows"] == st_no_cz["totalRows"]

    # Test status filter: Errors only (6 duplicate keys in official Metro 2033 Redux!)
    _select_dd(client, "cmbStatusFilter", "6")
    st_err = _loc_cmd(client, "get_state")
    assert st_err["filteredRows"] == st_err["errors"] and st_err["errors"] >= 6
    _select_dd(client, "cmbStatusFilter", "5")  # All issues
    assert _loc_cmd(client, "get_state")["filteredRows"] >= st_err["errors"]
    _select_dd(client, "cmbStatusFilter", "4")  # Empty translations
    assert _loc_cmd(client, "get_state")["filteredRows"] > 0
    _select_dd(client, "cmbStatusFilter", "0")  # All rows

    # Filter down to 1 unrelated row, then double-click issue #0 in lstIssues -> MUST clear filter and jump to issue row!
    _loc_cmd(client, "set_text", "txtSearch|ps4_speaker_volume")
    assert _loc_cmd(client, "get_state")["filteredRows"] == 1
    _click(client, "btnIssuesRefresh")
    st_jump = _loc_cmd(client, "dblclick_issue", "0")
    assert st_jump["ok"] is True
    assert st_jump["filteredRows"] == st_jump["totalRows"], "Double-clicking issue must clear obstructing filter"
    assert st_jump["activeCell"]["key"] in ("2033\\outro_bad", "2033\\outro_good", "2033\\intro")


# ============================================================================
# Test 3: Every Edit Button, Multiline Inspector, Add Lang, Copy Column, Undo/Redo
# ============================================================================

def test_03_all_edit_buttons_inspector_and_undo_redo(loc_gui_session):
    client = loc_gui_session
    _loc_cmd(client, "open_vfs")
    st0 = _loc_cmd(client, "get_state")
    base_total = st0["totalRows"]
    assert st0["dirty"] is False and st0["canUndo"] is False

    # 1. Direct inline grid cell edit (Row 0, Col 2 = RU)
    st1 = _loc_cmd(client, "edit_cell", "0|2|Тестовая правка через грид Ё")
    assert st1["ok"] is True
    assert st1["modifiedRows"] == 1 and st1["dirty"] is True and st1["canUndo"] is True
    assert st1["topRows"][0]["ru"] == "Тестовая правка через грид Ё"

    # 2. Bottom multiline Cell Inspector edit (with \r\n) + real [Apply] button click -> \r must be stripped to \n!
    _loc_cmd(client, "select_cell", "1,2")
    _loc_cmd(client, "set_text", "txtCellEditor|Первая строка\r\nВторая строка с ё")
    _click(client, "btnCellApply")
    st2 = _loc_cmd(client, "get_state")
    assert st2["modifiedRows"] == 2
    assert st2["topRows"][1]["ru"] == "Первая строка\nВторая строка с ё"
    assert "\r" not in st2["topRows"][1]["ru"]

    # 3. Real [Revert] button click on bottom inspector -> restores Row 1 RU back to original vanilla text!
    _click(client, "btnCellRevert")
    st3 = _loc_cmd(client, "get_state")
    assert st3["modifiedRows"] == 1
    assert st3["topRows"][1]["ru"] == st0["topRows"][1]["ru"]

    # 4. Real [+ Row] button click -> adds 1 new unique key row
    _click(client, "btnAddRow")
    st4 = _loc_cmd(client, "get_state")
    assert st4["totalRows"] == base_total + 1 and st4["addedRows"] == 1
    added_key = st4["activeCell"]["key"]
    assert added_key.startswith("new_string_")

    # Put Russian text on added row so we can test Duplicate & Copy Column!
    added_ws_row = st4["activeCell"]["wsRow"]
    _loc_cmd(client, "select_cell", f"ws:{added_ws_row},1")
    _loc_cmd(client, "set_text", "txtCellEditor|Новая реплика мода")
    _click(client, "btnCellApply")

    # 5. Real [Duplicate] button click -> creates *_copy row with identical RU text
    _click(client, "btnDuplicate")
    st5 = _loc_cmd(client, "get_state")
    assert st5["totalRows"] == base_total + 2 and st5["addedRows"] == 2
    assert st5["activeCell"]["key"] == f"{added_key}_copy"

    # 6. Copy Column (RU -> US, onlyEmpty=1, onlyFiltered=0, prefix="[TODO] ")
    # Filter to Added only first so we only copy our 2 new rows!
    _select_dd(client, "cmbStatusFilter", "3")  # Added only
    assert _loc_cmd(client, "get_state")["filteredRows"] == 2
    cp = _loc_cmd(client, "copy_column", "ru|us|1|1|[TODO] ")
    assert cp["ok"] is True and cp["copiedCells"] == 2
    assert cp["topRows"][0]["us"] == "[TODO] Новая реплика мода"
    assert cp["topRows"][1]["us"] == "[TODO] Новая реплика мода"
    _select_dd(client, "cmbStatusFilter", "0")

    # 7. Real [Delete] button click on single selected row (no modal confirmation for 1 row!)
    _click(client, "btnDelete")
    st6 = _loc_cmd(client, "get_state")
    assert st6["totalRows"] == base_total + 1 and st6["addedRows"] == 1

    # 8. Add new language column (ua -> stable_ua.lng) and verify checkbox appears!
    st_ua = _loc_cmd(client, "add_language", "ua|stable_ua.lng")
    assert st_ua["ok"] is True and st_ua["languages"] == 11
    _, dlg_idx = _get_dialog_tree(client)
    assert "chkLang_ua" in dlg_idx and dlg_idx["chkLang_ua"]["visible"] is True

    # 9. Real [Undo] and [Redo] button clicks all the way back to clean savepoint!
    _click(client, "btnUndo")  # undo Delete
    assert _loc_cmd(client, "get_state")["totalRows"] == base_total + 2
    _click(client, "btnRedo")  # redo Delete
    assert _loc_cmd(client, "get_state")["totalRows"] == base_total + 1

    steps = 0
    while _loc_cmd(client, "get_state")["canUndo"] and steps < 25:
        _click(client, "btnUndo")
        steps += 1
    st_clean = _loc_cmd(client, "get_state")
    assert st_clean["dirty"] is False, f"Expected dirty=False after full Undo, got {st_clean}"
    assert st_clean["totalRows"] == base_total
    assert st_clean["modifiedRows"] == 0 and st_clean["addedRows"] == 0


# ============================================================================
# Test 4: Inline Find & Replace Bar (Every Control)
# ============================================================================

def test_04_find_and_replace_bar_every_control(loc_gui_session):
    client = loc_gui_session
    _loc_cmd(client, "open_vfs")

    # Open inline Find & Replace bar via real toolbar button
    _click(client, "btnFindReplace")
    assert _loc_cmd(client, "get_state")["findBarVisible"] is True

    # Filter to a small predictable subset first ('ps4_speaker_volume' or 'credits')
    _loc_cmd(client, "set_text", "txtSearch|ps4_speaker_volume")
    assert _loc_cmd(client, "get_state")["filteredRows"] == 1

    # Configure Find & Replace: target = US (index 3: All visible=0, Key=1, RU=2, US=3)
    _loc_cmd(client, "set_text", "txtFind|VOLUME")
    _loc_cmd(client, "set_text", "txtReplace|AUDIO_GAIN")
    _select_dd(client, "cmbFindTarget", "US")
    _click(client, "chkFindCase")       # ON
    _click(client, "chkFindWholeWord")  # ON

    # Find Next / Find Prev
    _click(client, "btnFindNext")
    st_fn = _loc_cmd(client, "get_state")
    assert "1 / 1" in st_fn["findResult"]
    _click(client, "btnFindPrev")
    assert "1 / 1" in _loc_cmd(client, "get_state")["findResult"]

    # Replace One
    _click(client, "btnReplaceOne")
    st_rep1 = _loc_cmd(client, "get_state")
    assert "AUDIO_GAIN CONTROL" in st_rep1["topRows"][0]["us"]

    # Undo Replace One, then test Regex Replace All!
    _click(client, "btnUndo")
    assert "VOLUME CONTROL" in _loc_cmd(client, "get_state")["topRows"][0]["us"]

    _click(client, "chkFindWholeWord")  # OFF
    _click(client, "chkFindRegex")      # ON
    _loc_cmd(client, "set_text", "txtFind|(VOLUME) (CONTROL)")
    _loc_cmd(client, "set_text", "txtReplace|$2_$1")
    _click(client, "btnReplaceAll")
    st_ra = _loc_cmd(client, "get_state")
    assert "CONTROL_VOLUME" in st_ra["topRows"][0]["us"]

    # Undo Replace All and close Find bar via real [×] button
    _click(client, "btnUndo")
    assert "VOLUME CONTROL" in _loc_cmd(client, "get_state")["topRows"][0]["us"]
    _click(client, "btnCloseFind")
    assert _loc_cmd(client, "get_state")["findBarVisible"] is False


# ============================================================================
# Test 5: Real Windows Clipboard Excel TSV Copy/Paste (520 Rows x 3 Cols!)
# ============================================================================

def test_05_excel_clipboard_500_rows_copy_paste(loc_gui_session):
    client = loc_gui_session
    _loc_cmd(client, "open_vfs")
    base_total = _loc_cmd(client, "get_state")["totalRows"]

    # 1. Select 3x3 block (rows 0..2, cols 1..3 = Key, RU, US) and copy to real Windows clipboard!
    _loc_cmd(client, "select_range", "0,1,2,3")
    _loc_cmd(client, "copy_selection")
    clip = get_windows_clipboard_text()
    clip_lines = [ln for ln in clip.split("\r\n") if ln]
    assert len(clip_lines) == 3, f"Expected 3 TSV rows on clipboard, got {len(clip_lines)}"
    assert len(clip_lines[0].split("\t")) == 3

    # 2. Put a 520-row x 3-col Excel TSV block (with Cyrillic, "" quotes, multiline \n) onto Windows clipboard!
    rows_tsv = []
    for i in range(520):
        if i == 11:
            rows_tsv.append('e2e_clip_11\t"Цитата ""Метро""\nвторая строка"\t"Quote ""Metro""\nline two"')
        else:
            rows_tsv.append(f"e2e_clip_{i:03d}\tРусская строка {i} Ё\tEnglish line {i}")
    set_windows_clipboard_text("\r\n".join(rows_tsv) + "\r\n")

    # Select last row Key column -> paste -> auto-expands table by 519 rows!
    _loc_cmd(client, "select_cell", f"{base_total - 1},1")
    # Actually add 1 blank row at bottom first so we don't overwrite the last vanilla row
    _click(client, "btnAddRow")
    assert _loc_cmd(client, "get_state")["totalRows"] == base_total + 1
    _loc_cmd(client, "select_cell", f"{base_total},1")
    _loc_cmd(client, "paste_clipboard")

    st_pasted = _loc_cmd(client, "get_state")
    assert st_pasted["totalRows"] == base_total + 520
    c11_ru = _loc_cmd(client, "get_cell_by_key", "e2e_clip_11|ru")
    c11_us = _loc_cmd(client, "get_cell_by_key", "e2e_clip_11|us")
    assert c11_ru["found"] and c11_ru["value"] == 'Цитата "Метро"\nвторая строка'
    assert c11_us["found"] and c11_us["value"] == 'Quote "Metro"\nline two'

    # 3. Single-click Undo removes ALL 520 pasted rows atomically; Redo restores ALL 520!
    _click(client, "btnUndo")
    assert _loc_cmd(client, "get_state")["totalRows"] == base_total + 1
    _click(client, "btnRedo")
    assert _loc_cmd(client, "get_state")["totalRows"] == base_total + 520

    # 4. 1x1 Excel Fill onto multi-cell selection + Clear + Revert!
    set_windows_clipboard_text("FILLED_BLOCK")
    _loc_cmd(client, "select_range", "0,2,2,2")  # rows 0..2, RU col
    _loc_cmd(client, "paste_clipboard")
    st_fill = _loc_cmd(client, "get_state")
    assert all(st_fill["topRows"][r]["ru"] == "FILLED_BLOCK" for r in range(3))

    _loc_cmd(client, "select_range", "0,2,2,2")
    _loc_cmd(client, "clear_selection")
    assert all(_loc_cmd(client, "get_state")["topRows"][r]["ru"] == "" for r in range(3))

    _loc_cmd(client, "select_range", "0,2,2,2")
    _loc_cmd(client, "revert_selection")
    assert all(_loc_cmd(client, "get_state")["topRows"][r]["ru"] != "" for r in range(3))


# ============================================================================
# Test 6: All Source Formats (TSV, CSV BOM + ';', JSON, Excel XML) & Diff-Only Export
# ============================================================================

def test_06_all_source_formats_and_diff_export(loc_gui_session, tmp_path):
    client = loc_gui_session
    _loc_cmd(client, "open_vfs")
    base_total = _loc_cmd(client, "get_state")["totalRows"]

    # Make concrete tracked edits: modify 2 vanilla rows, add 3 new rows, add UA language
    _loc_cmd(client, "add_language", "ua|stable_ua.lng")
    _loc_cmd(client, "edit_cell", "0|2|Изменённая строка 0\nс переносом")
    _loc_cmd(client, "edit_cell", "1|3|Edited English Row 1")
    for idx in range(3):
        _loc_cmd(client, "select_cell", f"{base_total - 1 + idx},1")
        _click(client, "btnAddRow")
        wr = _loc_cmd(client, "get_state")["activeCell"]["wsRow"]
        _loc_cmd(client, "select_cell", f"ws:{wr},0")
        _loc_cmd(client, "set_text", f"txtCellEditor|src_mod_key_{idx}")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},1")
        _loc_cmd(client, "set_text", f"txtCellEditor|Мод текст {idx} Ё")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},2")
        _loc_cmd(client, "set_text", f"txtCellEditor|Mod text {idx}")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},11")  # UA is lang index 10 -> wsCol 11
        _loc_cmd(client, "set_text", f"txtCellEditor|Укр текст {idx} Ї")
        _click(client, "btnCellApply")

    # Export ALL 7 variants
    tsv_all = tmp_path / "all.tsv"
    tsv_mod = tmp_path / "mod_diff.tsv"
    csv_all = tmp_path / "all.csv"
    csv_mod = tmp_path / "mod_diff.csv"
    json_all = tmp_path / "all.json"
    json_mod = tmp_path / "mod_diff.json"
    xml_ru = tmp_path / "ru_export.xml"

    assert _loc_cmd(client, "export_source", f"tsv|0|{tsv_all}")["ok"]
    assert _loc_cmd(client, "export_source", f"tsv|1|{tsv_mod}")["ok"]
    assert _loc_cmd(client, "export_source", f"csv|0|{csv_all}")["ok"]
    assert _loc_cmd(client, "export_source", f"csv|1|{csv_mod}")["ok"]
    assert _loc_cmd(client, "export_source", f"json|0|{json_all}")["ok"]
    assert _loc_cmd(client, "export_source", f"json|1|{json_mod}")["ok"]
    assert _loc_cmd(client, "export_source", f"xml|0|{xml_ru}|ru")["ok"]

    # Verify TSV (All vs Diff-only) with independent Python csv.reader(delimiter='\t')
    with tsv_all.open("r", encoding="utf-8", newline="") as f:
        t_all_rows = list(csv.reader(f, delimiter="\t"))
    with tsv_mod.open("r", encoding="utf-8", newline="") as f:
        t_mod_rows = list(csv.reader(f, delimiter="\t"))
    assert len(t_all_rows) == 1 + base_total + 3
    assert len(t_mod_rows) == 1 + 5, f"Expected header + 5 modified/added rows in TSV diff, got {len(t_mod_rows)}"
    assert "ua" in t_mod_rows[0]
    assert t_mod_rows[1][t_mod_rows[0].index("ru")] == "Изменённая строка 0\nс переносом"

    # Verify CSV starts with UTF-8 BOM (EF BB BF) so Excel reads Cyrillic cleanly
    assert csv_all.read_bytes()[:3] == b"\xef\xbb\xbf"
    assert csv_mod.read_bytes()[:3] == b"\xef\xbb\xbf"
    with csv_mod.open("r", encoding="utf-8-sig", newline="") as f:
        c_mod_rows = list(csv.reader(f))
    assert len(c_mod_rows) == 1 + 5
    assert c_mod_rows[2][c_mod_rows[0].index("us")] == "Edited English Row 1"

    # Verify JSON schema and diff count with Python json.loads()
    j_all = json.loads(json_all.read_text(encoding="utf-8"))
    j_mod = json.loads(json_mod.read_text(encoding="utf-8"))
    assert j_all["format"] == "metroex-localization-v1"
    assert len(j_all["entries"]) == base_total + 3
    assert len(j_mod["entries"]) == 5
    assert j_mod["entries"][4]["ua"] == "Укр текст 2 Ї"

    # Verify Excel 2003 XML structure with ElementTree + strip <ss:MetroCharmap> and test import + Legacy MCP converter!
    xml_text = xml_ru.read_text(encoding="utf-8")
    assert "<ss:MetroCharmap>" in xml_text
    assert "src_mod_key_2" in xml_text
    assert "Мод текст 2 Ё" in xml_text
    root = ET.fromstring(xml_text)
    assert root.tag.endswith("Workbook")

    # Strip <ss:MetroCharmap> and convert via Legacy MCP tool_convert_localization!
    s0 = xml_text.index("<ss:MetroCharmap>")
    s1 = xml_text.index("</ss:MetroCharmap>") + len("</ss:MetroCharmap>")
    stripped_xml = tmp_path / "ru_no_charmap.xml"
    stripped_xml.write_text(xml_text[:s0] + xml_text[s1:], encoding="utf-8")
    legacy_lng = tmp_path / "legacy_from_stripped_xml.lng"
    conv = client.call_tool_json("tool_convert_localization", {"xml_path": str(stripped_xml), "output_lng_path": str(legacy_lng)})
    assert conv.get("ok") is True and legacy_lng.exists()
    parsed_legacy = parse_lng_binary(legacy_lng)
    legacy_dict = dict(parsed_legacy["entries"])
    assert legacy_dict["src_mod_key_2"] == "Мод текст 2 Ё"

    # Re-import JSON diff + Russian semicolon CSV + stripped XML into clean VFS base!
    _loc_cmd(client, "open_vfs")
    imp_j = _loc_cmd(client, "import_source", f"json|{json_mod}")
    assert imp_j["ok"] and imp_j["rowsUpdated"] == 2 and imp_j["rowsAdded"] == 3 and imp_j["languagesAdded"] == 1
    assert _loc_cmd(client, "get_cell_by_key", "src_mod_key_1|ua")["value"] == "Укр текст 1 Ї"

    semi_csv = tmp_path / "russian_excel_semi.csv"
    semi_csv.write_bytes("key;ru;us\r\nsrc_mod_key_0;Из русского Excel;From RU Excel\r\n".encode("utf-8-sig"))
    imp_c = _loc_cmd(client, "import_source", f"csv|{semi_csv}")
    assert imp_c["ok"] and imp_c["rowsUpdated"] == 1
    assert _loc_cmd(client, "get_cell_by_key", "src_mod_key_0|ru")["value"] == "Из русского Excel"

    imp_x = _loc_cmd(client, "import_source", f"xml|{stripped_xml}|ru")
    assert imp_x["ok"]
    assert _loc_cmd(client, "get_cell_by_key", "src_mod_key_0|ru")["value"] == "Мод текст 0 Ё"


# ============================================================================
# Test 7: Ground-Truth Binary .lng Verification, Backups, Mod Overlay & 2-Byte JP
# ============================================================================

def test_07_mod_overlay_and_binary_lng_ground_truth(loc_gui_session, tmp_path):
    client = loc_gui_session
    _loc_cmd(client, "open_vfs")

    # 1. Capture untouched vanilla ground truth by compiling unmodified RU + US into baseline_dir first
    baseline_dir = tmp_path / "vanilla_baseline"
    comp_base = _loc_cmd(client, "compile_lng", f"{baseline_dir}|ru,us|0")
    assert comp_base["ok"] is True
    orig_ru = parse_lng_binary(baseline_dir / "stable_ru.lng")["entries"]
    orig_us = parse_lng_binary(baseline_dir / "stable_us.lng")["entries"]
    assert len(orig_ru) > 27000 and len(orig_us) == len(orig_ru)

    # 2. Perform concrete real edits across RU, US, and new UA language:
    # - Edit row 0 RU (with ё, \n, %s)
    # - Edit row 1 US
    # - Delete row 2 (remember its key to verify deletion!)
    deleted_key = orig_ru[2][0]
    _loc_cmd(client, "edit_cell", "0|2|Отредактировано в MetroEX Ё\nНовая строка %s ($action_use$)")
    _loc_cmd(client, "edit_cell", "1|3|Edited in MetroEX Studio v0.7")
    _loc_cmd(client, "select_cell", "2,1")
    _click(client, "btnDelete")

    # - Duplicate row 3
    dup_src_key = orig_ru[4][0]  # row index shifted by -1 after deleting row 2!
    _loc_cmd(client, "select_cell", "3,1")
    _click(client, "btnDuplicate")
    dup_new_key = _loc_cmd(client, "get_state")["activeCell"]["key"]
    assert dup_new_key == f"{dup_src_key}_copy"

    # - Add 3 new mod keys + new language UA (ї, є, ґ)
    _loc_cmd(client, "add_language", "ua|stable_ua.lng")
    for i in range(3):
        cur_tot = _loc_cmd(client, "get_state")["totalRows"]
        _loc_cmd(client, "select_cell", f"{cur_tot - 1},1")
        _click(client, "btnAddRow")
        wr = _loc_cmd(client, "get_state")["activeCell"]["wsRow"]
        _loc_cmd(client, "select_cell", f"ws:{wr},0")
        _loc_cmd(client, "set_text", f"txtCellEditor|gt_mod_quest_{i}")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},1")
        _loc_cmd(client, "set_text", f"txtCellEditor|Квест мода {i} — Ёлка")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},2")
        _loc_cmd(client, "set_text", f"txtCellEditor|Mod Quest {i} — Ready")
        _click(client, "btnCellApply")
        _loc_cmd(client, "select_cell", f"ws:{wr},11")
        _loc_cmd(client, "set_text", f"txtCellEditor|Завдання {i}: Київ, єдність, ґрунт")
        _click(client, "btnCellApply")

    # 3. Compile RU, US, UA to mod_out/ (first pass)
    mod_out = tmp_path / "compiled_mod"
    comp1 = _loc_cmd(client, "compile_lng", f"{mod_out}|ru,us,ua|0")
    assert comp1["ok"] is True and len(comp1["compiledFiles"]) == 3
    pre_backup_ru_bytes = (mod_out / "stable_ru.lng").read_bytes()

    # 4. Edit 1 more row and re-compile with createBackups=1 -> verify backup directory preserves exact prior bytes!
    _loc_cmd(client, "edit_cell", "5|2|Вторая итерация после бэкапа")
    comp2 = _loc_cmd(client, "compile_lng", f"{mod_out}|ru,us,ua|1")
    assert comp2["ok"] is True and comp2["backupDir"] != ""
    backup_ru_path = Path(comp2["backupDir"]) / "stable_ru.lng"
    assert backup_ru_path.exists()
    assert backup_ru_path.read_bytes() == pre_backup_ru_bytes, "Backup .lng bytes do not match pre-overwrite file!"

    # 5. INDEPENDENT PURE-PYTHON BINARY AUDIT of all 3 compiled .lng files!
    parsed_ru = parse_lng_binary(mod_out / "stable_ru.lng")
    parsed_us = parse_lng_binary(mod_out / "stable_us.lng")
    parsed_ua = parse_lng_binary(mod_out / "stable_ua.lng")

    ru_entries = parsed_ru["entries"]
    us_entries = parsed_us["entries"]
    ua_entries = parsed_ua["entries"]

    expected_count = len(orig_ru) - 1 + 1 + 3  # -1 deleted, +1 duplicated, +3 added
    assert len(ru_entries) == expected_count
    assert len(us_entries) == expected_count
    assert len(ua_entries) == expected_count

    # Verify edits, additions, duplicates, and deletions verbatim
    assert ru_entries[0][1] == "Отредактировано в MetroEX Ё\nНовая строка %s ($action_use$)"
    assert "\r" not in ru_entries[0][1]
    assert us_entries[1][1] == "Edited in MetroEX Studio v0.7"
    assert ru_entries[5][1] == "Вторая итерация после бэкапа"
    assert all(k != deleted_key for (k, _v) in ru_entries), f"Deleted key {deleted_key} still present in compiled .lng!"

    ru_map_tail = dict(ru_entries[-3:])
    us_map_tail = dict(us_entries[-3:])
    ua_map_tail = dict(ua_entries[-3:])
    for i in range(3):
        k = f"gt_mod_quest_{i}"
        assert ru_map_tail[k] == f"Квест мода {i} — Ёлка"
        assert us_map_tail[k] == f"Mod Quest {i} — Ready"
        assert ua_map_tail[k] == f"Завдання {i}: Київ, єдність, ґрунт"

    # Verify ALL remaining 27,000+ untouched vanilla entries stayed 100% character-for-character identical!
    # Original rows [6 .. N-1] shifted by 0 net offset (since -1 at row 2 and +1 dup at row 4 -> same indices >= 6!)
    untouched_checked = 0
    for idx in range(6, len(orig_ru)):
        assert ru_entries[idx] == orig_ru[idx], f"Untouched RU row {idx} corrupted: {ru_entries[idx]} != {orig_ru[idx]}"
        assert us_entries[idx] == orig_us[idx], f"Untouched US row {idx} corrupted: {us_entries[idx]} != {orig_us[idx]}"
        untouched_checked += 1
    assert untouched_checked > 27000

    # 6. Apply compiled mod folder back onto a fresh VFS via [Mod Overlay] -> verify diff detection!
    _loc_cmd(client, "open_vfs")
    ov = _loc_cmd(client, "apply_overlay", str(mod_out))
    assert ov["ok"] is True
    assert ov["hasOverlay"] is True
    assert ov["overlayFiles"] == 3
    assert ov["overlayLangsAdded"] == 1
    assert ov["overlayRowsModified"] >= 3
    assert ov["overlayRowsAdded"] == 4  # 1 duplicated + 3 new mod keys
    assert _loc_cmd(client, "get_cell_by_key", "gt_mod_quest_2|ua")["value"] == "Завдання 2: Київ, єдність, ґрунт"

    # Also test [Set Current State as Base Snapshot] clears modified/added counters
    _loc_cmd(client, "set_base")
    st_base = _loc_cmd(client, "get_state")
    assert st_base["modifiedRows"] == 0 and st_base["addedRows"] == 0 and st_base["dirty"] is False

    # 7. Test [Open Single .lng] + 2-byte compile on real Redux SDK stable_jp.lng (1,328 chars, 8,300+ 2-byte codes)!
    if SDK_JP_LNG.exists():
        jp_orig = parse_lng_binary(SDK_JP_LNG)
        r_jp = _loc_cmd(client, "open_single", str(SDK_JP_LNG))
        assert r_jp["ok"] is True and r_jp["totalRows"] == len(jp_orig["entries"])
        _loc_cmd(client, "edit_cell", "0|2|メトロEX テスト漢字 龍")
        jp_out_dir = tmp_path / "jp_compiled"
        c_jp = _loc_cmd(client, "compile_lng", f"{jp_out_dir}|jp|0")
        assert c_jp["ok"] is True and c_jp["compiledFiles"][0]["twoByteCharCount"] > 5000

        jp_reloaded = parse_lng_binary(jp_out_dir / "stable_jp.lng")
        assert len(jp_reloaded["entries"]) == len(jp_orig["entries"])
        assert jp_reloaded["entries"][0][1] == "メトロEX テスト漢字 龍"
        assert jp_reloaded["entries"][1:] == jp_orig["entries"][1:], "Non-edited Japanese 2-byte rows must be 100% intact!"


# ============================================================================
# Test 8: Metro Last Light Redux 10-Language Smoke Edit & Binary .lng Audit
# ============================================================================

def test_08_last_light_redux_smoke_edit_and_compile(loc_gui_session, tmp_path):
    client = loc_gui_session
    if not (GAME_DIR_LL / "content.vfx").exists():
        pytest.skip(f"Metro Last Light Redux not found: {GAME_DIR_LL}")

    client.call_tool_json("ui_interact", {"action": "close_dialog"})
    opened_ll = client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_LL)})
    assert opened_ll.get("ok") is True

    try:
        _click(client, "localizationEditorToolStripMenuItem")
        time.sleep(0.6)
        st = _loc_cmd(client, "get_state")
        assert st["ok"] is True and st["languages"] == 10 and st["totalRows"] > 27000

        orig_r0_ru = st["topRows"][0]["ru"]
        orig_r1_us = st["topRows"][1]["us"]
        _loc_cmd(client, "edit_cell", "0|2|Last Light Redux Тест Ё")
        _loc_cmd(client, "edit_cell", "1|3|Last Light Redux Test US")

        ll_out = tmp_path / "ll_compiled"
        comp = _loc_cmd(client, "compile_lng", f"{ll_out}|ru,us|0")
        assert comp["ok"] is True and len(comp["compiledFiles"]) == 2

        p_ru = parse_lng_binary(ll_out / "stable_ru.lng")["entries"]
        p_us = parse_lng_binary(ll_out / "stable_us.lng")["entries"]
        assert len(p_ru) == st["totalRows"] and len(p_us) == st["totalRows"]
        assert p_ru[0][1] == "Last Light Redux Тест Ё" and p_ru[0][1] != orig_r0_ru
        assert p_us[1][1] == "Last Light Redux Test US" and p_us[1][1] != orig_r1_us
    finally:
        # Switch back to Metro 2033 Redux cleanly for subsequent visual tests
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
        time.sleep(0.3)


# ============================================================================
# Test 9: Visual Layout Audit (100% / 125% / 150% DPI, RU/EN, Popups, Maximized)
# ============================================================================

def test_09_visual_layout_maximize_and_multi_dpi(loc_gui_session):
    client = loc_gui_session
    main_before = client.call_tool_json("app_get_ui_tree", {"max_depth": 1}).get("bounds") or {}

    top_btns = [
        "btnOpenMenu", "btnSourceMenu", "btnCompile", "btnUndo", "btnRedo",
        "btnAddRow", "btnDuplicate", "btnDelete", "btnCopyCol", "btnFindReplace", "btnValidate"
    ]
    filter_ctrls = ["txtSearch", "btnClearSearch", "cmbSearchScope", "cmbStatusFilter", "btnAddLang"]

    cases = [
        ("ru", 100, "loc_e2e_01_ru_100.png"),
        ("en", 100, "loc_e2e_02_en_100.png"),
        ("ru", 125, "loc_e2e_03_ru_125.png"),
        ("ru", 150, "loc_e2e_04_ru_150.png"),
        ("en", 150, "loc_e2e_05_en_150.png"),
    ]

    for lang, scale, fname in cases:
        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale})
        time.sleep(0.25)
        _click(client, "localizationEditorToolStripMenuItem")
        time.sleep(0.6)

        dlg_root, idx = _get_dialog_tree(client)
        _assert_no_overlap_or_clip(idx["pnlTopActions"], top_btns, idx, f"{lang}_{scale}_top")
        _assert_no_overlap_or_clip(idx["pnlFilterBar"], filter_ctrls, idx, f"{lang}_{scale}_filter")

        if lang == "ru" and scale == 100:
            # Also open inline Find & Replace bar and verify zero overlap inside it!
            _click(client, "btnFindReplace")
            _, idx_fr = _get_dialog_tree(client)
            _assert_no_overlap_or_clip(
                idx_fr["pnlFindBar"],
                ["txtFind", "txtReplace", "cmbFindTarget", "chkFindCase", "chkFindWholeWord",
                 "chkFindRegex", "btnFindPrev", "btnFindNext", "btnReplaceOne", "btnReplaceAll", "btnCloseFind"],
                idx_fr,
                "ru_100_findbar",
            )
            _save_shot(client, "dialog", "loc_e2e_01b_findbar_ru_100.png")
            _click(client, "btnCloseFind")

            # Test Maximized window column stretch (Screenshot 1 fix!)
            st_max = _loc_cmd(client, "set_maximized", "true")
            assert st_max["maximized"] is True
            total_col_w = sum(c["width"] for c in st_max["gridColWidths"])
            dgv_w = st_max["dgvClientWidth"]
            assert total_col_w >= dgv_w * 0.85, (
                f"Maximized language columns did not expand to fill grid: cols={total_col_w}px vs dgv={dgv_w}px"
            )
            _save_shot(client, "dialog", "loc_e2e_06_maximized_ru_100.png")
            _loc_cmd(client, "set_maximized", "false")

        _save_shot(client, "dialog", fname)

    client.call_tool_json("ui_interact", {"action": "close_dialog"})
    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
    time.sleep(0.25)

    main_after = client.call_tool_json("app_get_ui_tree", {"max_depth": 1}).get("bounds") or {}
    assert main_after.get("w", 0) >= main_before.get("w", 0) - 4
    assert main_after.get("h", 0) >= main_before.get("h", 0) - 4
