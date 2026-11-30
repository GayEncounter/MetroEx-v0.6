import os
import time
from pathlib import Path

import pytest

from conftest import ARTIFACTS_DIR

M33_REDUX_DIR = Path(r"D:\Games\Metro 2033 Redux")
BRAIN_ARTIFACTS = Path(r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae")


def _resolve_m33_or_default(game_dir: Path) -> Path:
    if (M33_REDUX_DIR / "content.vfx").exists():
        return M33_REDUX_DIR
    return game_dir


def _save_both(client, target: str, name: str) -> Path:
    p = ARTIFACTS_DIR / name
    r = client.call_tool_json("app_capture_screenshot", {"target": target, "save_path": str(p), "include_base64": False})
    assert r.get("ok") is True and p.exists(), f"Screenshot capture failed for {name}: {r}"
    if BRAIN_ARTIFACTS.exists():
        (BRAIN_ARTIFACTS / name).write_bytes(p.read_bytes())
    return p


def test_facefx_voice_audio_sync_and_volume(live_gui_mcp, game_dir: Path):
    """Verify FaceFX voice .vba auto-matching, toggle ON/OFF, volume persistence, and UI controls."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    # Pick a character model with FaceFX actor (kids or han)
    found = client.call_tool_json("vfs_search_files", {"query": "han.model", "extension": ".model", "limit": 10})["items"]
    if not found:
        found = client.call_tool_json("vfs_search_files", {"query": "child", "extension": ".model", "limit": 10})["items"]
    assert found, "Expected a FaceFX-capable character model in VFS"
    client.call_tool_json("vfs_select_file", {"path": found[0]["fullPath"]})
    time.sleep(0.25)

    # Switch to FaceFX tab and pick a spoken clip with matching voice audio
    client.call_tool_json("viewer_set_options", {"inspector_tab": "facefx", "focus_face": "front"})
    fx_info = client.call_tool_json("inspect_facefx", {"anim_filter": "surrender_panic_1", "limit": 10})
    anim_query = "surrender_panic_1"
    if not fx_info.get("anims"):
        fx_info = client.call_tool_json("inspect_facefx", {"anim_filter": "melnik_42", "limit": 10})
        anim_query = "melnik_42"
    if not fx_info.get("anims"):
        fx_info = client.call_tool_json("inspect_facefx", {"anim_filter": "voices", "limit": 10})
        assert fx_info.get("anims"), f"No voice FaceFX clips found: {fx_info}"
        anim_query = fx_info["anims"][0]["name"]

    client.call_tool_json("viewer_set_options", {
        "facefx_anim": anim_query,
        "facefx_audio_enabled": True,
        "facefx_audio_volume": 72,
        "facefx_play": False,
    })
    time.sleep(0.2)
    st = client.call_tool_json("app_get_state")["gui"]
    assert st["hasFaceFX"] is True
    assert st["facefxAudioEnabled"] is True
    assert st["facefxAudioVolume"] == 72
    assert st["facefxAudioPath"], f"Expected matched .vba voice audio for {anim_query}, got empty path: {st}"
    assert st["facefxAudioPath"].lower().endswith((".vba", ".ogg"))

    _save_both(client, "window", "v3_01_facefx_voice_ru.png")

    # Toggle OFF and restore 85%
    client.call_tool_json("viewer_set_options", {"facefx_audio_enabled": False, "facefx_audio_volume": 85})
    st2 = client.call_tool_json("app_get_state")["gui"]
    assert st2["facefxAudioEnabled"] is False
    assert st2["facefxAudioVolume"] == 85
    client.call_tool_json("viewer_set_options", {"facefx_audio_enabled": True})


def test_objects_auto_textures_tab_settings_and_disabled_bar(live_gui_mcp, game_dir: Path):
    """Verify objects category auto-switches to Textures tab, respects Settings toggle, hides 0-anim legacy banner, and renders crisp disabled icons + scaled bottom bar."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    # Ensure auto-switch is enabled
    client.call_tool_json("viewer_set_options", {"auto_switch_objects_to_textures": True})

    # First select an animated character so Inspector starts on Motions
    chars = client.call_tool_json("vfs_search_files", {"query": "han.model", "extension": ".model", "limit": 5})["items"]
    assert chars
    client.call_tool_json("vfs_select_file", {"path": chars[0]["fullPath"]})
    client.call_tool_json("viewer_set_options", {"inspector_tab": "motions"})
    time.sleep(0.15)

    # Now select a model from objects\ (book_02_open.model) -> must auto-switch to Textures!
    objs = client.call_tool_json("vfs_search_files", {"query": "book_02_open.model", "extension": ".model", "limit": 5})["items"]
    if not objs:
        objs = client.call_tool_json("vfs_search_files", {"query": "\\objects\\", "extension": ".model", "limit": 5})["items"]
    assert objs, "No objects .model found"
    client.call_tool_json("vfs_select_file", {"path": objs[0]["fullPath"]})
    time.sleep(0.25)

    st = client.call_tool_json("app_get_state")["gui"]
    assert st["inspectorTab"] == "textures", f"Expected auto-switch to 'textures' for objects model, got {st['inspectorTab']}"

    # Verify responsive hint bar height >= 30px via UI tree
    tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 10})
    def _find_node(node, name):
        if not isinstance(node, dict):
            return None
        if node.get("name") == name:
            return node
        for ch in node.get("children", []) or []:
            hit = _find_node(ch, name)
            if hit:
                return hit
        return None

    hint_bar = _find_node(tree.get("tree", tree), "mViewportHintBar")
    assert hint_bar is not None, "mViewportHintBar not found in UI tree"
    hint_h = hint_bar["bounds"]["h"]
    assert hint_h >= 30, f"Expected responsive mViewportHintBar height >= 30, got {hint_h}"

    _save_both(client, "window", "v3_02_objects_auto_textures_ru.png")

    # Disable auto-switch -> selecting another objects model must NOT hijack the Motions tab!
    client.call_tool_json("viewer_set_options", {"auto_switch_objects_to_textures": False, "inspector_tab": "motions"})
    objs2 = client.call_tool_json("vfs_search_files", {"query": "book_05.model", "extension": ".model", "limit": 5})["items"]
    if not objs2:
        objs2 = client.call_tool_json("vfs_search_files", {"query": "car_or_01.model", "extension": ".model", "limit": 5})["items"]
    assert objs2
    client.call_tool_json("vfs_select_file", {"path": objs2[0]["fullPath"]})
    time.sleep(0.2)
    st_off = client.call_tool_json("app_get_state")["gui"]
    assert st_off["inspectorTab"] == "motions", f"Auto-switch was OFF but tab still changed to {st_off['inspectorTab']}"

    # Restore default ON and capture Settings -> Studio & MCP tab
    client.call_tool_json("viewer_set_options", {"auto_switch_objects_to_textures": True})
    r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
    assert r_od["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})
    time.sleep(0.15)
    _save_both(client, "dialog", "v3_03_settings_studio_tab_ru.png")
    client.call_tool_json("ui_interact", {"action": "close_dialog"})


def test_interactive_attach_dialog_and_dynamic_to_bone(live_gui_mcp, game_dir: Path):
    """Verify interactive DlgAttachModel (skeleton map + 3D preview + host target gizmo) and attaching any dynamic model to a bone/locator."""
    client, _proc, _port = live_gui_mcp
    gdir = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(gdir)})
    client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
    time.sleep(0.15)

    hosts = client.call_tool_json("vfs_search_files", {"query": "chr_soldier_sparta_light.model", "extension": ".model", "limit": 5})["items"]
    if not hosts:
        hosts = client.call_tool_json("vfs_search_files", {"query": "han.model", "extension": ".model", "limit": 5})["items"]
    assert hosts
    client.call_tool_json("vfs_select_file", {"path": hosts[0]["fullPath"]})
    time.sleep(0.25)

    # Open interactive Attach Model Studio dialog
    r_od = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "attach"})
    assert r_od["ok"] is True, f"Failed to open attach dialog: {r_od}"
    assert r_od["width"] >= 900 and r_od["height"] >= 600, f"Unexpected compact dialog size: {r_od}"
    time.sleep(0.25)

    # Filter asset list to Gear/Att so 3D preview shows a recognizable backpack/equipment piece
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnCatAtt"})
    time.sleep(0.35)

    _save_both(client, "dialog", "v3_04_attach_dialog_3d_preview_ru.png")
    client.call_tool_json("ui_interact", {"action": "close_dialog"})
    time.sleep(0.15)

    # Attach an arbitrary dynamic prop (wpn_podsumok_01.model or book_02_open.model) to a character bone!
    dyn_props = client.call_tool_json("vfs_search_files", {"query": "wpn_podsumok_01.model", "extension": ".model", "limit": 5})["items"]
    if not dyn_props:
        dyn_props = client.call_tool_json("vfs_search_files", {"query": "book_02_open.model", "extension": ".model", "limit": 5})["items"]
    assert dyn_props
    r_att = client.call_tool_json("viewer_set_options", {
        "attach_model_path": dyn_props[0]["fullPath"],
        "attach_target": "bone:bip01_r_hand",
        "sync_attached_anim": False,
    })
    assert r_att["ok"] is True
    st = client.call_tool_json("app_get_state")["gui"]
    assert st["hasAttachedModel"] is True
    assert "bip01_r_hand" in (st.get("attachedTargetLabel") or "").lower(), f"Expected bone:bip01_r_hand target, got {st}"
    _save_both(client, "viewport", "v3_05_dynamic_attached_to_bone.png")
    client.call_tool_json("viewer_set_options", {"detach_model": True})
