"""Tier 3: Live GUI + Streamable HTTP MCP + DirectX 11 Visual Smoke Tests.

Launches real MetroEX.exe with --mcp --mcp-port <free_port>, verifies:
- Streamable HTTP MCP handshake (initialize, Mcp-Session-Id, tools/list, resources)
- Dark Studio UI control tree integrity (Explorer, Viewers, Inspector, LogConsole, Toolbar, StatusStrip)
- Opening real Metro Last Light Redux game folder inside GUI
- Switching viewers (Texture, 3D Model + animations + LOD + wireframe + collision, Sound, Localization)
- Real PNG screenshots of both full MainForm window and DX11 3D viewport (non-blank pixel variance check)
- TelemetryLog health (zero unhandled crashes)
"""

import base64
import ctypes
import ctypes.wintypes as wt
import io
import json
import subprocess
import time
from pathlib import Path

from PIL import Image, ImageStat
import requests

from conftest import ARTIFACTS_DIR, METROEX_EXE, HttpMcpClient, find_free_port


def _collect_control_names(node, acc):
    name = node.get("name", "")
    if name:
        acc[name] = node
    for ch in node.get("children", []):
        _collect_control_names(ch, acc)


def _assert_non_blank_png(png_bytes: bytes, label: str):
    assert png_bytes[:8] == b"\x89PNG\r\n\x1a\n", f"{label}: invalid PNG signature"
    with Image.open(io.BytesIO(png_bytes)) as im:
        w, h = im.size
        assert w >= 200 and h >= 150, f"{label}: suspicious dimensions {w}x{h}"
        rgb = im.convert("RGB")
        stat = ImageStat.Stat(rgb)
        max_stddev = max(stat.stddev)
        assert max_stddev > 2.0, f"{label}: screenshot looks completely blank/solid (stddev={stat.stddev})"
        return w, h


def test_live_gui_startup_and_ui_tree(live_gui_mcp):
    client, proc, port = live_gui_mcp

    state = client.call_tool_json("app_get_state")
    assert state["mode"] == "gui"
    assert state["gui"]["mcpRunning"] is True
    assert state["gui"]["mcpPort"] == port
    assert state["gui"]["dx11Initialized"] is True
    assert state["gui"]["activePanel"] == "Welcome"
    assert state["gui"]["archiveDashboardVisible"] is False

    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 14})
    controls = {}
    _collect_control_names(ui_tree, controls)

    required_controls = [
        "MainForm",
        "toolStrip1",
        "statusStrip1",
        "splitContainer1",
        "splitRight",
        "splitCenter",
        "filterableTreeView",
        "btnChipAll",
        "btnChipModels",
        "btnChipTextures",
        "btnChipSounds",
        "btnChipLoc",
        "btnExplorerDeep",
        "btnExplorerCollapseAll",
        "pnlViewers",
        "pnlMetaProps",
        "mViewportHost",
        "mViewportTopBar",
        "btnVpFocus",
        "btnVpCameraMenu",
        "btnVpShadingMenu",
        "btnVpOverlaysMenu",
        "btnVpRigMenu",
        "btnVpAttach",
        "btnVpAutoAttach",
        "btnVpHudProps",
        "btnVpPrecisionToggle",
        "mRenderPanel",
        "mImagePanel",
        "btnImgAlpha",
        "mSoundPanel",
        "mLocalizationPanel",
        "mModelInfoPanel",
        "btnToggleRigLayers",
        "pnlModelGlobalFooter",
        "mImageInfoPanel",
        "logConsolePanel",
    ]
    for ctrl in required_controls:
        assert ctrl in controls, f"Missing required Studio UI control: {ctrl}"

    # Capture welcome state screenshot
    shot_path = ARTIFACTS_DIR / "01_welcome_dark_studio.png"
    res = client.call_tool(
        "app_capture_screenshot",
        {"target": "window", "save_path": str(shot_path), "include_base64": True},
    )
    assert not res.get("isError", False)
    assert len(res["content"]) == 2 and res["content"][1]["type"] == "image"
    png_bytes = base64.b64decode(res["content"][1]["data"])
    _assert_non_blank_png(png_bytes, "welcome_window")
    assert shot_path.exists()


def test_live_gui_open_game_and_cycle_all_viewers(live_gui_mcp, game_dir: Path):
    client, proc, port = live_gui_mcp

    opened = client.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})
    assert opened["ok"] is True
    assert opened["summary"]["gameVersion"] == "Redux (2033 / Last Light)"

    # Verify Dynamic Archive Dashboard replaced the empty Welcome prompt
    st_dash = client.call_tool_json("app_get_state")["gui"]
    assert st_dash["activePanel"] == "Welcome"
    assert st_dash["archiveDashboardVisible"] is True
    dash_shot = ARTIFACTS_DIR / "01b_archive_dashboard.png"
    res_dash = client.call_tool("app_capture_screenshot", {"target": "window", "save_path": str(dash_shot)})
    _assert_non_blank_png(base64.b64decode(res_dash["content"][1]["data"]), "archive_dashboard")

    # 1. Select & render a real 2D texture
    textures = client.call_tool_json("vfs_search_files", {"extension": ".512c", "limit": 10})["items"]
    if not textures:
        textures = client.call_tool_json("vfs_search_files", {"extension": ".512", "limit": 10})["items"]
    assert len(textures) > 0

    sel_tex = client.call_tool_json("vfs_select_file", {"path": textures[0]["fullPath"]})
    assert sel_tex["ok"] is True
    assert sel_tex["activePanel"] == "Texture"

    v_alpha = client.call_tool_json("viewer_set_options", {"alpha": False, "image_zoom": 2.0})
    assert v_alpha["alpha"] is False
    assert abs(v_alpha["imageZoom"] - 2.0) < 0.05
    v_alpha2 = client.call_tool_json("viewer_set_options", {"alpha": True, "image_zoom": 1.0})
    assert v_alpha2["alpha"] is True
    assert abs(v_alpha2["imageZoom"] - 1.0) < 0.05

    tex_shot = ARTIFACTS_DIR / "02_texture_viewer.png"
    res_tex = client.call_tool("app_capture_screenshot", {"target": "window", "save_path": str(tex_shot)})
    _assert_non_blank_png(base64.b64decode(res_tex["content"][1]["data"]), "texture_window")

    # 2. Select & render a real animated 3D model in DX11
    weapon_models = client.call_tool_json("vfs_search_files", {"query": "weapons", "extension": ".model", "limit": 60})["items"]
    all_models = client.call_tool_json("vfs_search_files", {"extension": ".model", "limit": 120})["items"]
    chosen_model = None
    for m in weapon_models + all_models:
        info = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
        if info.get("ok") and info["isAnimated"] and len(info["motions"]) > 0 and info["totalVertices"] > 200:
            chosen_model = m["fullPath"]
            break
    assert chosen_model is not None, "Could not find animated model for DX11 test"

    sel_mdl = client.call_tool_json("vfs_select_file", {"path": chosen_model})
    assert sel_mdl["ok"] is True
    assert sel_mdl["activePanel"] == "Model"

    # Inspect currently loaded model directly (no path argument!)
    live_mdl = client.call_tool_json("inspect_model")
    assert live_mdl["ok"] is True and live_mdl["isAnimated"] is True

    # Exercise DX11 viewer options: grid, bones, pan+fly+focus, presets, motion, anim seek, orbit, wireframe, collision
    v_move = client.call_tool_json(
        "viewer_set_options",
        {"grid": True, "bones": True, "pan_dx": 220.0, "fly_forward": 2.0},
    )
    assert v_move["grid"] is True and v_move["bones"] is True
    assert sum(c * c for c in v_move["cameraTarget"]) > 0.25

    v_focus = client.call_tool_json("viewer_set_options", {"bones": False, "focus": True})
    assert all(abs(c) < 1e-3 for c in v_focus["cameraTarget"])

    v_front = client.call_tool_json("viewer_set_options", {"preset": "front"})
    assert abs(v_front["cameraYaw"] - 0.0) < 1.0
    v_top = client.call_tool_json("viewer_set_options", {"preset": "top"})
    assert abs(v_top["cameraPitch"] - 85.0) < 1.0

    v1 = client.call_tool_json(
        "viewer_set_options",
        {
            "preset": "iso",
            "motion_index": 0,
            "anim_time": 0.15,
            "wireframe": False,
            "collision": False,
            "orbit_dx": 25.0,
            "orbit_dy": -10.0,
        },
    )
    assert v1["ok"] is True and v1["motionIndex"] == 0

    # Capture full window + raw DX11 viewport
    mdl_shot = ARTIFACTS_DIR / "03_model_3d_dark_studio.png"
    res_mdl = client.call_tool("app_capture_screenshot", {"target": "window", "save_path": str(mdl_shot)})
    _assert_non_blank_png(base64.b64decode(res_mdl["content"][1]["data"]), "model_window")

    vp_shot = ARTIFACTS_DIR / "04_dx11_viewport_direct.png"
    res_vp = client.call_tool("app_capture_screenshot", {"target": "viewport", "save_path": str(vp_shot)})
    _assert_non_blank_png(base64.b64decode(res_vp["content"][1]["data"]), "dx11_viewport")

    # Wireframe mode visual verification
    v2 = client.call_tool_json("viewer_set_options", {"wireframe": True, "collision": True})
    assert v2["wireframe"] is True and v2["collision"] is True
    wf_shot = ARTIFACTS_DIR / "05_model_wireframe.png"
    res_wf = client.call_tool("app_capture_screenshot", {"target": "window", "save_path": str(wf_shot)})
    _assert_non_blank_png(base64.b64decode(res_wf["content"][1]["data"]), "model_wireframe")

    # 3. Select a real sound (.vba)
    sounds = client.call_tool_json("vfs_search_files", {"extension": ".vba", "limit": 5})["items"]
    assert len(sounds) > 0
    sel_snd = client.call_tool_json("vfs_select_file", {"path": sounds[0]["fullPath"]})
    assert sel_snd["ok"] is True and sel_snd["activePanel"] == "Sound"

    # 4. Select a real localization (.lng)
    locs = client.call_tool_json("vfs_search_files", {"extension": ".lng", "limit": 5})["items"]
    assert len(locs) > 0
    sel_loc = client.call_tool_json("vfs_select_file", {"path": locs[0]["fullPath"]})
    assert sel_loc["ok"] is True and sel_loc["activePanel"] == "Localization"

    # 5. Check telemetry logs & MCP resource read
    logs = client.call_tool_json("app_get_logs", {"category": "mcp", "limit": 50})
    assert logs["count"] >= 5

    vfs_res = client.request("resources/read", {"uri": "metroex://vfs/summary"})["result"]["contents"][0]
    vfs_summary = json.loads(vfs_res["text"])
    assert vfs_summary["loaded"] is True


def test_live_gui_deep_collapse_popups_and_dialogs(live_gui_mcp):
    """Verify real UI interactions: Explorer Deep Collapse, Collapse All, clear filter, live popups, and dialogs."""
    client, proc, port = live_gui_mcp

    # 1. Type filter via real UI textbox & verify clear button appears
    flt = client.call_tool_json("ui_interact", {"action": "type_filter", "value": ".model"})
    assert flt["ok"] is True and flt["clearButtonVisible"] is True

    # 2. Expand nested folders under content\meshes
    for path in (r"content\meshes", r"content\meshes\dynamic"):
        ex = client.call_tool_json("ui_interact", {"action": "tree_expand", "target": path})
        assert ex["ok"] is True and ex["isExpanded"] is True

    # 3. With Deep Collapse ON (default), collapsing content\meshes recursively folds descendants
    col = client.call_tool_json("ui_interact", {"action": "tree_collapse", "target": r"content\meshes"})
    assert col["ok"] is True and col["isExpanded"] is False and col["deepCollapseTree"] is True
    reexp = client.call_tool_json("ui_interact", {"action": "tree_expand", "target": r"content\meshes"})
    assert reexp["directChildrenExpanded"] == 0 and reexp["totalDescendantsExpanded"] == 0

    # 4. Toggle Deep OFF via real btnExplorerDeep -> child expansion is preserved across collapse/expand
    t_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnExplorerDeep"})
    assert t_off["ok"] is True and t_off["deepCollapseTree"] is False
    client.call_tool_json("ui_interact", {"action": "tree_expand", "target": r"content\meshes\dynamic"})
    client.call_tool_json("ui_interact", {"action": "tree_collapse", "target": r"content\meshes"})
    shallow = client.call_tool_json("ui_interact", {"action": "tree_expand", "target": r"content\meshes"})
    assert shallow["directChildrenExpanded"] >= 1

    # Restore Deep ON and verify Collapse All button
    t_on = client.call_tool_json("ui_interact", {"action": "click", "target": "btnExplorerDeep"})
    assert t_on["deepCollapseTree"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnExplorerCollapseAll"})
    after_all = client.call_tool_json("ui_interact", {"action": "tree_expand", "target": "content"})
    assert after_all["totalDescendantsExpanded"] == 0

    # Clear search via real clear button
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnClearFilter"})

    # 5. Live dropdowns & context menus render cleanly onto window screenshot
    dd1 = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "toolBtnFileOpen"})
    assert dd1["ok"] is True and dd1["visible"] is True
    res_dd = client.call_tool("app_capture_screenshot", {"target": "window"})
    _assert_non_blank_png(base64.b64decode(res_dd["content"][1]["data"]), "open_dropdown_live")
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    cm_f = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "ctxMenuExportFolder", "value": r"content\meshes"})
    assert cm_f["ok"] is True and cm_f["visible"] is True and cm_f["itemCount"] == 5
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    # 6. Live dialogs (Settings with Studio & MCP tab + About)
    dlg = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
    assert dlg["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageMcp"})
    res_dlg = client.call_tool("app_capture_screenshot", {"target": "dialog"})
    _assert_non_blank_png(base64.b64decode(res_dlg["content"][1]["data"]), "settings_dialog_live")
    client.call_tool_json("ui_interact", {"action": "close_dialog"})

    dlg_ab = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "about"})
    assert dlg_ab["ok"] is True and "MetroEX" in dlg_ab["title"]
    client.call_tool_json("ui_interact", {"action": "close_dialog"})

    # 7. Real UI Auto-Play animation toggle on an animated model
    weapon_models = client.call_tool_json("vfs_search_files", {"query": "weapons", "extension": ".model", "limit": 50})["items"]
    anim_path = None
    for m in weapon_models:
        mi = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
        if mi.get("ok") and mi["isAnimated"] and len(mi["motions"]) >= 2:
            anim_path = m["fullPath"]
            break
    if anim_path:
        client.call_tool_json("vfs_select_file", {"path": anim_path})
        # Default Auto-Play is ON -> selecting motion 0 in UI starts playing automatically
        r_m0 = client.call_tool_json("ui_interact", {"action": "select_motion", "value": "0"})
        assert r_m0["ok"] is True and r_m0["autoPlayAnimations"] is True and r_m0["playingAnim"] is True
        # Click real btnAutoPlayAnim -> OFF, stop, then select motion 1 -> stays paused
        r_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnAutoPlayAnim"})
        assert r_off["ok"] is True and r_off["autoPlayAnimations"] is False
        client.call_tool_json("viewer_set_options", {"play_anim": False})
        r_m1 = client.call_tool_json("ui_interact", {"action": "select_motion", "value": "1"})
        assert r_m1["ok"] is True and r_m1["playingAnim"] is False
        # Click real btnAutoPlayAnim -> ON -> immediately resumes playing the selected motion!
        r_on = client.call_tool_json("ui_interact", {"action": "click", "target": "btnAutoPlayAnim"})
        assert r_on["ok"] is True and r_on["autoPlayAnimations"] is True and r_on["playingAnim"] is True
        client.call_tool_json("viewer_set_options", {"play_anim": False})


def test_live_gui_studio_phases_1_to_4(live_gui_mcp):
    """End-to-end verification for Studio Roadmap Phases 1-4 (Lock Root, 5 Shading Modes, Attach, 2D Channels/Mips/Redux TexDB, Text/Hex, Audio Waveform, Recent Archives, Filtered Export)."""
    client, proc, port = live_gui_mcp

    # Phase 1: Lock Root, Shading Modes, Motion Filter, DlgAttachModel
    mdls = client.call_tool_json("vfs_search_files", {"query": "hud", "extension": ".model", "limit": 20})["items"]
    anim_mdl = None
    for m in mdls:
        info = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
        if info.get("ok") and info["isAnimated"] and len(info["motions"]) >= 5:
            anim_mdl = m["fullPath"]
            break
    if anim_mdl:
        assert client.call_tool_json("vfs_select_file", {"path": anim_mdl})["ok"] is True
        flt_m = client.call_tool_json("ui_interact", {"action": "filter_motions", "value": "idle"})
        assert flt_m["ok"] is True and flt_m["filteredMotions"] <= flt_m["totalMotions"]
        client.call_tool_json("ui_interact", {"action": "filter_motions", "value": ""})

        st0 = client.call_tool_json("viewer_set_options", {"motion_index": 0, "play_anim": False, "anim_time": 0.2, "lock_root": False})
        assert st0["lockRootMotion"] is False
        client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpLockRoot"})
        assert client.call_tool_json("app_get_state")["gui"]["lockRootMotion"] is True

        for expected_mode in (1, 2, 3, 4, 0):
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpShading"})
            assert client.call_tool_json("app_get_state")["gui"]["shadingMode"] == expected_mode

        dlg_att = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "attach"})
        assert dlg_att["ok"] is True
        client.call_tool_json("ui_interact", {"action": "close_dialog"})

    # Phase 2: 2D Channels, Mips, and Redux Textures Database Viewer
    tex512 = client.call_tool_json("vfs_search_files", {"extension": ".512", "limit": 5})["items"]
    if not tex512:
        tex512 = client.call_tool_json("vfs_search_files", {"extension": ".512c", "limit": 5})["items"]
    assert len(tex512) > 0
    assert client.call_tool_json("vfs_select_file", {"path": tex512[0]["fullPath"]})["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnImgChR"})
    assert client.call_tool_json("app_get_state")["gui"]["imageChannel"] == 2
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnImgChRgba"})
    st_mip = client.call_tool_json("viewer_set_options", {"image_mip": 2})
    assert st_mip["imageMip"] == 2 and st_mip["imageMipWidth"] == 128

    dlg_db = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "textures_db"})
    assert dlg_db["ok"] is True
    assert client.call_tool_json("app_get_state")["gui"]["texturesDbIndexedCount"] > 1000
    client.call_tool_json("ui_interact", {"action": "close_dialog"})

    # Phase 3: Text/Hex Previewer + Interactive Audio Studio
    bins = client.call_tool_json("vfs_search_files", {"query": "textures", "extension": ".bin", "limit": 5})["items"]
    if bins:
        sel_b = client.call_tool_json("vfs_select_file", {"path": bins[0]["fullPath"]})
        assert sel_b["ok"] is True and sel_b["activePanel"] == "Text"
        assert client.call_tool_json("app_get_state")["gui"]["textHexMode"] is True

    sounds = client.call_tool_json("vfs_search_files", {"extension": ".vba", "limit": 10})["items"]
    assert len(sounds) > 0
    assert client.call_tool_json("vfs_select_file", {"path": sounds[0]["fullPath"]})["ok"] is True
    st_a = client.call_tool_json("viewer_set_options", {"audio_volume": 0.5, "audio_seek": 0.25})
    assert abs(st_a["audioVolume"] - 0.5) < 0.02
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnAudioMute"})
    assert client.call_tool_json("app_get_state")["gui"]["audioMuted"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnAudioMute"})
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnStop"})

    # Phase 4: Recent Archives & Filtered Search Export count
    st_p4 = client.call_tool_json("app_get_state")["gui"]
    assert st_p4["recentArchivesCount"] >= 1
    client.call_tool_json("ui_interact", {"action": "type_filter", "value": ".lng"})
    assert client.call_tool_json("app_get_state")["gui"]["filteredFilesCount"] > 0
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnClearFilter"})


def test_live_gui_animation_studio_controls_and_mcp(live_gui_mcp, tmp_path: Path):
    """Exercise all 4 new MCP tools in live GUI mode AND drive real WinForms Animation Studio controls via ui_interact."""
    client, proc, port = live_gui_mcp

    # Prefer Metro 2033 Redux 34_han_bandana.model, fallback to any animated human model
    preferred = r"content\meshes\dynamic\human\34_han_bandana.model"
    mdl_info = client.call_tool_json("inspect_model", {"path": preferred})
    is_han = bool(mdl_info.get("ok") and mdl_info.get("isAnimated") and len(mdl_info.get("motions", [])) > 10)
    if is_han:
        model_path = preferred
    else:
        candidates = client.call_tool_json(
            "vfs_search_files", {"query": "human", "extension": ".model", "limit": 60}
        )["items"]
        model_path = None
        for m in candidates:
            mi = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
            if mi.get("ok") and mi.get("isAnimated") and len(mi.get("motions", [])) >= 20:
                model_path = m["fullPath"]
                break
        assert model_path is not None, "Could not find animated human model for Animation Studio GUI test"

    sel = client.call_tool_json("vfs_select_file", {"path": model_path})
    assert sel["ok"] is True and sel["activePanel"] == "Model"

    # Verify new Animation Studio UI controls exist in live WinForms tree
    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
    controls = {}
    _collect_control_names(ui_tree, controls)
    for ctrl in (
        "btnVpCameraMenu",
        "btnVpOverlaysMenu",
        "btnVpRigMenu",
        "btnToggleRigLayers",
        "pnlModelGlobalFooter",
        "btnTabMotions",
        "btnTabBones",
        "btnTabFaceFX",
        "cmbPartitionMode",
        "btnSecFace",
        "btnSecSolo",
        "btnSecAll",
        "chkBoneNames",
        "chkDrivenTwist",
        "txtBoneFilter",
        "txtFaceFXFilter",
        "cmbFaceFXLang",
        "pnlSparkline",
    ):
        assert ctrl in controls, f"Missing new Animation Studio UI control: {ctrl}"

    # Select motion and pause at a deterministic timestamp
    motion_opt = {"motion_name": "mili_attack_left_3"} if is_han else {"motion_index": 0}
    client.call_tool_json("viewer_set_options", {**motion_opt, "play_anim": False, "anim_time": 0.5})

    # 1. Live MCP tools (operating directly on currently loaded GUI model / live RenderPanel pose)
    an = client.call_tool_json("analyze_animation", {"partition_mode": "auto"})
    assert an["ok"] is True and an["sampledFrames"] >= 2
    if is_han:
        assert an["resolvedPartitionName"] == "default"
        assert an["summary"]["maxRootStepM"] < 0.08
        assert an["summary"]["faceMeanBindDeltaMm"] < 0.01

    audit = client.call_tool_json("audit_model_animations", {"partition_mode": "auto", "limit": 15, "top_k": 5})
    assert audit["ok"] is True and audit["auditedMotions"] == 15 and audit["failedLoadMotions"] == 0

    live_bm = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert live_bm["ok"] is True and live_bm["source"] == "live"
    if is_han:
        assert live_bm["returnedBones"] == 42
        # Default Base Face Pose (Auto -> face_idle_khan) keeps Khan's face intact during body combat animation
        assert any(b["drivenByBaseFace"] for b in live_bm["bones"])
        assert max(b["bindDeltaMm"] for b in live_bm["bones"]) > 10.0
        # Turning Base Face off proves body clip still masks all 42 bn_* to raw bind (0.00 mm)
        client.call_tool_json("viewer_set_options", {"face_base_mode": "off"})
        live_bm_raw = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
        assert all(b["bindDeltaMm"] < 0.01 for b in live_bm_raw["bones"])
        client.call_tool_json("viewer_set_options", {"face_base_mode": "auto"})

    live_fx = client.call_tool_json("inspect_facefx", {"anim_filter": "khan_04" if is_han else "", "limit": 10})
    assert live_fx["ok"] is True and live_fx["numMasterBones"] >= 40 and live_fx["matchedSkeletonBones"] >= 40

    # 2. Real WinForms UI control tests via ui_interact (NEVER bypassing UI!)
    # Viewport HUD: btnVpProj (Persp <-> Ortho) and btnVpBoneNames (Names)
    st0 = client.call_tool_json("app_get_state")["gui"]
    r_proj1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpProj"})
    assert r_proj1["ok"] is True and r_proj1["projectionOrtho"] is (not st0["projectionOrtho"])
    r_proj2 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpProj"})
    assert r_proj2["ok"] is True and r_proj2["projectionOrtho"] is st0["projectionOrtho"]

    r_names1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpBoneNames"})
    assert r_names1["ok"] is True and r_names1["showBoneNames"] is (not st0["boneNames"])
    if not r_names1["showBoneNames"]:
        r_names1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpBoneNames"})
        assert r_names1["showBoneNames"] is True

    # Motions tab: cmbPartitionMode open_dropdown + select_dropdown
    r_tab_m = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})
    assert r_tab_m["ok"] is True and r_tab_m["activeInspectorTab"] == "motions"

    r_pm_open = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "cmbPartitionMode"})
    assert r_pm_open["ok"] is True and r_pm_open["droppedDown"] is True and r_pm_open["itemCount"] >= 4
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    r_pm_raw = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbPartitionMode", "value": "All Raw"})
    assert r_pm_raw["ok"] is True and r_pm_raw["partitionMode"] == "raw"
    r_pm_delta = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbPartitionMode", "value": "Delta-Retarget Face"})
    assert r_pm_delta["ok"] is True and r_pm_delta["partitionMode"] == "delta_face"
    r_pm_auto = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbPartitionMode", "value": "Auto (Engine)"})
    assert r_pm_auto["ok"] is True and r_pm_auto["partitionMode"] == "auto"

    # Bones tab: btnTabBones, btnSecFace, btnSecSolo, btnSecAll, chkBoneNames, chkDrivenTwist, txtBoneFilter
    r_tab_b = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabBones"})
    assert r_tab_b["ok"] is True and r_tab_b["activeInspectorTab"] == "bones"

    r_all0 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnSecAll"})
    assert r_all0["ok"] is True and r_all0["boneSectionMask"] == 0x1FF

    r_face_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnSecFace"})
    assert r_face_off["ok"] is True and (r_face_off["boneSectionMask"] & 0x008) == 0

    # Select a facial bone then click btnSecSolo -> isolates Face section (0x008)
    client.call_tool_json("viewer_set_options", {"selected_bone": "bn_jaw" if is_han else "0"})
    r_solo = client.call_tool_json("ui_interact", {"action": "click", "target": "btnSecSolo"})
    assert r_solo["ok"] is True
    if is_han:
        assert r_solo["boneSectionMask"] == 0x008

    r_all1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnSecAll"})
    assert r_all1["ok"] is True and r_all1["boneSectionMask"] == 0x1FF

    names_before = client.call_tool_json("app_get_state")["gui"]["boneNames"]
    r_chk_n = client.call_tool_json("ui_interact", {"action": "click", "target": "chkBoneNames"})
    assert r_chk_n["ok"] is True and r_chk_n["showBoneNames"] is (not names_before)
    r_chk_n2 = client.call_tool_json("ui_interact", {"action": "click", "target": "chkBoneNames"})
    assert r_chk_n2["ok"] is True and r_chk_n2["showBoneNames"] is names_before

    driven_before = client.call_tool_json("app_get_state")["gui"]["evalDrivenBones"]
    client.call_tool_json("ui_interact", {"action": "click", "target": "chkDrivenTwist"})
    assert client.call_tool_json("app_get_state")["gui"]["evalDrivenBones"] is (not driven_before)
    client.call_tool_json("ui_interact", {"action": "click", "target": "chkDrivenTwist"})
    assert client.call_tool_json("app_get_state")["gui"]["evalDrivenBones"] is driven_before

    r_bf = client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtBoneFilter", "value": "bn_jaw" if is_han else "bip01"})
    assert r_bf["ok"] is True and r_bf["filteredCount"] >= 1
    client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtBoneFilter", "value": ""})

    # FaceFX tab: btnTabFaceFX, cmbFaceFXLang open_dropdown + select_dropdown, txtFaceFXFilter
    r_tab_fx = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabFaceFX"})
    assert r_tab_fx["ok"] is True and r_tab_fx["activeInspectorTab"] == "facefx"

    r_lang_open = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "cmbFaceFXLang"})
    assert r_lang_open["ok"] is True and r_lang_open["itemCount"] >= 1
    client.call_tool_json("ui_interact", {"action": "close_popups"})
    r_lang_sel = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbFaceFXLang", "value": "0"})
    assert r_lang_sel["ok"] is True

    r_fxf = client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtFaceFXFilter", "value": "khan_04" if is_han else "idle"})
    assert r_fxf["ok"] is True and (not is_han or r_fxf["filteredCount"] >= 1)
    client.call_tool_json("ui_interact", {"action": "type_filter", "target": "txtFaceFXFilter", "value": ""})

    # Return cleanly to Motions tab
    r_tab_m2 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})
    assert r_tab_m2["ok"] is True and r_tab_m2["activeInspectorTab"] == "motions"


def test_live_gui_focus_face_and_precision_angles(live_gui_mcp):
    """Verify full-body Focus framing, auto-detected FaceBounds, Face angle presets, and 0-drift 0.1/1/5/15 deg stepping."""
    client, proc, port = live_gui_mcp

    # Prefer 34_han.model or 34_han_bandana.model (full human with 42 facial bones)
    model_path = None
    for cand in (
        r"content\meshes\dynamic\human\34_han.model",
        r"content\meshes\dynamic\human\34_han_bandana.model",
    ):
        mi = client.call_tool_json("inspect_model", {"path": cand})
        if mi.get("ok") and mi.get("isAnimated"):
            model_path = cand
            break
    if not model_path:
        cands = client.call_tool_json("vfs_search_files", {"query": "human", "extension": ".model", "limit": 50})["items"]
        for m in cands:
            mi = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
            if mi.get("ok") and mi.get("isAnimated") and mi.get("totalVertices", 0) > 1000:
                model_path = m["fullPath"]
                break
    assert model_path is not None

    sel = client.call_tool_json("vfs_select_file", {"path": model_path})
    assert sel["ok"] is True and sel["activePanel"] == "Model"

    # Verify all Viewport Precision & Face drawer controls exist in live WinForms tree
    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
    controls = {}
    _collect_control_names(ui_tree, controls)
    for ctrl in (
        "btnVpPrecisionToggle",
        "mViewportPrecisionBar",
        "btnVpCameraMenu",
        "btnVpFace",
        "cmbVpFacePreset",
        "btnVpFaceBox",
        "btnStep01",
        "btnStep1",
        "btnStep5",
        "btnStep15",
        "btnYawMinus",
        "btnYawPlus",
        "btnPitchPlus",
        "btnPitchMinus",
        "btnPitchZero",
    ):
        assert ctrl in controls, f"Missing new camera precision UI control: {ctrl}"

    # Verify precision drawer toggles cleanly via btnVpPrecisionToggle
    r_tog = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpPrecisionToggle"})
    assert r_tog["ok"] is True
    if not r_tog["precisionBarVisible"]:
        r_tog = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpPrecisionToggle"})
        assert r_tog["precisionBarVisible"] is True

    # 1. Full-object Focus & presets (Ortho + Persp) must frame entire ~1.85m character (dist > 1.95m)
    v_ortho_right = client.call_tool_json("viewer_set_options", {"projection": "ortho", "preset": "right"})
    assert v_ortho_right["projectionOrtho"] is True
    assert abs(v_ortho_right["cameraYaw"] - 90.0) < 0.1
    assert abs(v_ortho_right["cameraPitch"] - 0.0) < 0.1
    assert v_ortho_right["cameraDistance"] > 1.90, f"Full-body ortho dist too tight (cropping risk!): {v_ortho_right['cameraDistance']}"

    # Verify Bottom & Left preset buttons via real ui_interact clicks
    r_bot = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpBottom"})
    assert r_bot["ok"] is True and abs(r_bot["cameraPitch"] - (-85.0)) < 0.5
    r_left = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpLeft"})
    assert r_left["ok"] is True and abs(r_left["cameraYaw"] - (-90.0)) < 0.5

    # 2. Auto-detected FaceBounds metadata + Focus Face via real UI button & Face preset dropdown
    fb = v_ortho_right["faceBounds"]
    assert fb["valid"] is True
    assert fb["source"] == "skinned_vertices"
    assert fb["vertexCount"] >= 50 and fb["boneCount"] >= 10
    assert fb["recommendedDist"] < v_ortho_right["cameraDistance"] * 0.45

    r_face = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpFace"})
    assert r_face["ok"] is True
    assert r_face["cameraDistance"] < 0.90
    assert abs(r_face["cameraPitch"] - 0.0) < 0.2

    r_fbox = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpFaceBox"})
    assert r_fbox["ok"] is True and r_fbox["showFaceBounds"] is True

    # Open & select real Face Angle dropdown (cmbVpFacePreset)
    r_dd = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "cmbVpFacePreset"})
    assert r_dd["ok"] is True and r_dd["droppedDown"] is True and r_dd["itemCount"] >= 12
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    r_high = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbVpFacePreset", "value": "High +28"})
    assert r_high["ok"] is True and abs(r_high["cameraPitch"] - 28.0) < 0.2
    r_low = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbVpFacePreset", "value": "Low -28"})
    assert r_low["ok"] is True and abs(r_low["cameraPitch"] - (-28.0)) < 0.2
    r_bot_f = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbVpFacePreset", "value": "Bot -85"})
    assert r_bot_f["ok"] is True and abs(r_bot_f["cameraPitch"] - (-85.0)) < 0.2

    # 3. Axis-locked precision angle stepping (0.1 / 1 / 5 / 15 deg) via real UI buttons with 0.0 deg cross-axis drift
    client.call_tool_json("viewer_set_options", {"face_preset": "front"})
    st_start = client.call_tool_json("app_get_state")["gui"]
    y0, p0 = st_start["cameraYaw"], st_start["cameraPitch"]

    r_s01 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnStep01"})
    assert r_s01["ok"] is True and abs(r_s01["angleStepDeg"] - 0.1) < 1e-4
    r_yp = client.call_tool_json("ui_interact", {"action": "click", "target": "btnYawPlus"})
    assert abs(r_yp["cameraYaw"] - (y0 + 0.1)) < 1e-3
    assert abs(r_yp["cameraPitch"] - p0) < 1e-4, f"Pitch drifted during Yaw +0.1 step: {r_yp['cameraPitch']} vs {p0}"

    r_s15 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnStep15"})
    assert r_s15["ok"] is True and abs(r_s15["angleStepDeg"] - 15.0) < 1e-4
    y1 = r_yp["cameraYaw"]
    r_pp = client.call_tool_json("ui_interact", {"action": "click", "target": "btnPitchPlus"})
    assert abs(r_pp["cameraPitch"] - (p0 + 15.0)) < 1e-3
    assert abs(r_pp["cameraYaw"] - y1) < 1e-4, f"Yaw drifted during Pitch +15 step: {r_pp['cameraYaw']} vs {y1}"

    # Level pitch back to 0.0 without touching Yaw
    r_p0 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnPitchZero"})
    assert abs(r_p0["cameraPitch"] - 0.0) < 1e-4
    assert abs(r_p0["cameraYaw"] - y1) < 1e-4

    # Verify MCP direct exact step_yaw_deg / step_pitch_deg / yaw_deg / pitch_deg
    v_step = client.call_tool_json("viewer_set_options", {"step_yaw_deg": 1.0})
    assert abs(v_step["cameraYaw"] - (y1 + 1.0)) < 1e-3 and abs(v_step["cameraPitch"] - 0.0) < 1e-4
    v_exact = client.call_tool_json("viewer_set_options", {"pitch_deg": -22.5, "show_face_bounds": False})
    assert abs(v_exact["cameraPitch"] - (-22.5)) < 1e-3 and abs(v_exact["cameraYaw"] - (y1 + 1.0)) < 1e-4
    assert v_exact["showFaceBounds"] is False


def test_live_gui_facial_substs_and_base_face_layers(live_gui_mcp, game_dir: Path):
    """Verify Chunk 34 motion_substs, default Base Face Pose layer, ResolveAutoPartition fix on Miller/Anna, +Delta, and Motion Category UI."""
    client, proc, port = live_gui_mcp
    summ = client.call_tool_json("vfs_get_summary")
    if not summ.get("loaded") or str(game_dir).lower() not in (summ.get("rootPath") or "").lower():
        assert client.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})["ok"] is True

    han_path = r"content\meshes\dynamic\human\34_han_bandana.model"
    han_info = client.call_tool_json("inspect_model", {"path": han_path})
    if not (han_info.get("ok") and han_info.get("isAnimated")):
        pytest.skip("34_han_bandana.model not available in test game archive")

    # 1. inspect_model exposes Chunk 34 motionSubsts, defaultFaceIdle, faceDelta, and motion categories
    assert len(han_info.get("motionSubsts", [])) >= 6
    assert han_info["defaultFaceIdleName"].lower() == "face_idle_khan"
    assert han_info["faceDeltaName"].lower() == "face_idle_delta"
    motions_by_name = {m["name"].lower(): m for m in han_info["motions"]}
    assert motions_by_name["mili_attack_left_3"]["category"] == "body"
    assert motions_by_name["face_idle_khan"]["category"] == "face_model"
    assert motions_by_name["face_idle_0"]["category"] == "face_model"
    assert motions_by_name["face_idle_0"].get("substTarget", "").lower() == "face_idle_khan"
    assert motions_by_name["face_idle_delta"]["category"] == "face_delta"
    assert motions_by_name["face_idle_delta"]["isDelta"] is True
    assert motions_by_name["face_idle_miller"]["category"] == "face_other"

    # 2. Selecting 34_han_bandana immediately applies Base Face Pose (face_idle_khan) with zero distortion
    sel = client.call_tool_json("vfs_select_file", {"path": han_path})
    assert sel["ok"] is True and sel["activePanel"] == "Model"
    st = client.call_tool_json("app_get_state")["gui"]
    assert st["faceBaseMode"] == "auto"
    assert st["activeBaseFaceName"].lower() == "face_idle_khan"
    assert st["applyMotionSubst"] is True
    assert st["hasFaceDelta"] is True

    bm0 = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert bm0["ok"] is True and bm0["returnedBones"] == 42
    assert any(b["drivenByBaseFace"] for b in bm0["bones"])
    assert max(b["bindDeltaMm"] for b in bm0["bones"]) > 10.0

    # 3. Verify all new Motions tab facial controls exist in live WinForms UI tree & work via real ui_interact
    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
    controls = {}
    _collect_control_names(ui_tree, controls)
    for ctrl in ("cmbFaceBase", "btnFaceDelta", "btnMotionSubst", "cmbMotionCategory", "lblMotionSubstInfo"):
        assert ctrl in controls, f"Missing facial layer UI control: {ctrl}"

    # Motion category filter dropdown
    cat_model = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionCategory", "value": "Face (This Model)"})
    assert cat_model["ok"] is True and 4 <= cat_model["filteredMotions"] <= 40
    cat_delta = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionCategory", "value": "Face (Delta)"})
    assert cat_delta["ok"] is True and cat_delta["filteredMotions"] >= 1
    cat_all = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbMotionCategory", "value": "All"})
    assert cat_all["ok"] is True and cat_all["filteredMotions"] == len(han_info["motions"])

    # Chunk 34 substitution toggle on face_idle_0 -> face_idle_khan
    face0_idx = motions_by_name["face_idle_0"]["index"]
    sel_m = client.call_tool_json("ui_interact", {"action": "select_motion", "value": str(face0_idx)})
    assert sel_m["ok"] is True and sel_m["resolvedMotionName"].lower() == "face_idle_khan"
    client.call_tool_json("viewer_set_options", {"play_anim": False})

    r_sub_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnMotionSubst"})
    assert r_sub_off["ok"] is True and r_sub_off["applyMotionSubst"] is False
    assert r_sub_off["resolvedMotionName"].lower() == "face_idle_0"

    r_sub_on = client.call_tool_json("ui_interact", {"action": "click", "target": "btnMotionSubst"})
    assert r_sub_on["ok"] is True and r_sub_on["applyMotionSubst"] is True
    assert r_sub_on["resolvedMotionName"].lower() == "face_idle_khan"

    # Toggle +Delta overlay ON -> layers face_idle_delta cleanly on top of Base Face Pose
    client.call_tool_json("viewer_set_options", {"motion_index": -1})
    r_delta_on = client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceDelta"})
    assert r_delta_on["ok"] is True and r_delta_on["enableFaceDelta"] is True
    client.call_tool_json("viewer_set_options", {"face_delta_time": 2.0})
    bm_delta = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert any(b["drivenByBaseFace"] for b in bm_delta["bones"])
    assert any(b["drivenByFaceDelta"] for b in bm_delta["bones"])
    r_delta_off = client.call_tool_json("ui_interact", {"action": "click", "target": "btnFaceDelta"})
    assert r_delta_off["ok"] is True and r_delta_off["enableFaceDelta"] is False

    # Toggle Face Base dropdown Off -> raw bind (0 mm) -> Auto -> face_idle_khan restored
    r_fb_off = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbFaceBase", "value": "Off (Raw Bind)"})
    assert r_fb_off["ok"] is True and r_fb_off["faceBaseMode"] == "off"
    bm_off = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert all(b["bindDeltaMm"] < 0.01 for b in bm_off["bones"])

    r_fb_auto = client.call_tool_json("ui_interact", {"action": "select_dropdown", "target": "cmbFaceBase", "value": "0"})
    assert r_fb_auto["ok"] is True and r_fb_auto["faceBaseMode"] == "auto"
    assert r_fb_auto["activeBaseFaceName"].lower() == "face_idle_khan"

    # 4. Miller, Anna & Kid: ResolveAutoPartition fix + auto Base Face Pose on load
    miller_path = r"content\meshes\dynamic\human\story_characters\chr_miller\chr_miller.model"
    assert client.call_tool_json("vfs_select_file", {"path": miller_path})["ok"] is True
    st_m = client.call_tool_json("app_get_state")["gui"]
    assert st_m["activeBaseFaceName"].lower() == "face_idle_miller"
    bm_m = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert max(b["bindDeltaMm"] for b in bm_m["bones"]) > 15.0
    an_m = client.call_tool_json("analyze_animation", {"motion_name": "face_idle_miller", "partition_mode": "auto"})
    assert an_m["ok"] is True and an_m["resolvedPartitionName"] == "head"

    anna_path = r"content\meshes\dynamic\human\story_characters\anna\anna_new.model"
    assert client.call_tool_json("vfs_select_file", {"path": anna_path})["ok"] is True
    st_a = client.call_tool_json("app_get_state")["gui"]
    assert st_a["activeBaseFaceName"].lower() == "face_idle_anna_1"
    bm_a = client.call_tool_json("inspect_bone_metrics", {"section_filter": "face"})
    assert max(b["bindDeltaMm"] for b in bm_a["bones"]) > 10.0

    kid_path = r"content\meshes\dynamic\human\story_characters\chr_npc\chr_npc\chr_npc_kid_boy02.model"
    assert client.call_tool_json("vfs_select_file", {"path": kid_path})["ok"] is True
    st_k = client.call_tool_json("app_get_state")["gui"]
    assert st_k["activeBaseFaceName"].lower() == "kid_face_idle_artyom_boy"


def _find_gui_hwnds(pid: int):
    """Find live MainForm, leaf RenderPanel, TreeView, Motions ListBox, and Inspector ComboBox HWNDs."""
    user32 = ctypes.windll.user32
    WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    main_hwnd = [None]
    def enum_top(h, lp):
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user32.IsWindowVisible(h):
            buf = ctypes.create_unicode_buffer(256)
            user32.GetWindowTextW(h, buf, 256)
            if "MetroEX" in buf.value:
                main_hwnd[0] = h
                return False
        return True
    user32.EnumWindows(WNDENUMPROC(enum_top), 0)
    assert main_hwnd[0] is not None, f"Could not find visible MetroEX main window for pid={pid}"

    rp_best = [None, 0]
    tv_hwnd = [None]
    motions_lb = [None, 0]
    combos = []

    def enum_child(h, lp):
        if user32.IsWindowVisible(h):
            rc = wt.RECT()
            user32.GetWindowRect(h, ctypes.byref(rc))
            area = max(0, rc.right - rc.left) * max(0, rc.bottom - rc.top)
            cls = ctypes.create_unicode_buffer(128)
            user32.GetClassNameW(h, cls, 128)
            cls_u = cls.value.upper()
            if "SYSTREEVIEW32" in cls_u:
                tv_hwnd[0] = h
            elif "LISTBOX" in cls_u and area > motions_lb[1]:
                motions_lb[0], motions_lb[1] = h, area
            elif "COMBOBOX" in cls_u:
                combos.append((h, (rc.left, rc.top, rc.right, rc.bottom)))
            has_kids = [False]
            def check_kid(kh, klp):
                has_kids[0] = True
                return False
            user32.EnumChildWindows(h, WNDENUMPROC(check_kid), 0)
            if not has_kids[0] and area > rp_best[1]:
                rp_best[0], rp_best[1] = h, area
        return True
    user32.EnumChildWindows(main_hwnd[0], WNDENUMPROC(enum_child), 0)
    assert rp_best[0] is not None, "Could not find visible DX11 RenderPanel HWND"
    return main_hwnd[0], rp_best[0], tv_hwnd[0], motions_lb[0], combos


def _find_control_window_rect(ui_tree: dict, control_name: str):
    """Compute (left, top, right, bottom) of a named control relative to MainForm window origin."""
    def walk(node, ox, oy):
        b = node.get("bounds") or {}
        nx = ox + int(b.get("x", 0))
        ny = oy + int(b.get("y", 0))
        nw = int(b.get("w", 0))
        nh = int(b.get("h", 0))
        if node.get("name") == control_name:
            return (nx, ny, nx + nw, ny + nh)
        for ch in node.get("children", []) or []:
            res = walk(ch, nx, ny)
            if res is not None:
                return res
        return None
    # MainForm top-level bounds are screen coords; shift origin to (0, 0) for window screenshot coords
    root_b = ui_tree.get("bounds") or {}
    return walk(ui_tree, -int(root_b.get("x", 0)), -int(root_b.get("y", 0)))


def _assert_combo_has_no_white_chrome(png_bytes: bytes, rect, label: str):
    """Verify a DarkComboBox screenshot crop has ZERO bright white native Win32 border/arrow pixels."""
    with Image.open(io.BytesIO(png_bytes)) as im:
        rgb = im.convert("RGB")
        x0, y0, x1, y1 = rect
        # Clamp within image bounds (account for non-client window titlebar offset if needed via safe margin)
        x0 = max(0, min(rgb.width - 1, x0))
        y0 = max(0, min(rgb.height - 1, y0))
        x1 = max(x0 + 1, min(rgb.width, x1))
        y1 = max(y0 + 1, min(rgb.height, y1))
        crop = rgb.crop((x0, y0, x1, y1))
        px = crop.load()
        cw, ch = crop.size
        white_pixels = 0
        for yy in range(ch):
            for xx in range(cw):
                r, g, b = px[xx, yy]
                # Native Windows ComboBox white border / dropdown button is >= (235, 235, 235)
                # Dark Studio text max is ~220-230, never solid pure white blocks; border/arrow zone must stay dark!
                is_edge_or_arrow = (xx < 2 or xx >= cw - 18 or yy < 2 or yy >= ch - 2)
                if is_edge_or_arrow and r > 205 and g > 205 and b > 205:
                    white_pixels += 1
        assert white_pixels == 0, (
            f"{label}: detected {white_pixels} bright white native Win32 chrome pixels in DarkComboBox "
            f"rect={rect} (white-flash regression!)"
        )


def test_live_gui_rmb_wasd_fly_and_zero_combo_flash(live_gui_mcp, game_dir: Path):
    """End-to-end Win32 input regression test for:
    1) Holding RMB + moving mouse at 125Hz + pressing WASD simultaneously (anti-WM_TIMER-starvation + real Win32 pipeline)
    2) Focus/capture acquisition when right-clicking RenderPanel from unfocused Explorer TreeView or Motions ListBox
    3) Bitwise button check (RMB + XButton1) and WM_CONTEXTMENU suppression
    4) Zero repaint storm & zero white chrome flashing on Partition and Face Base DarkComboBoxes during WASD & RMB+WASD
    """
    client, proc, port = live_gui_mcp
    summ = client.call_tool_json("vfs_get_summary")
    if not summ.get("loaded") or str(game_dir).lower() not in (summ.get("rootPath") or "").lower():
        assert client.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})["ok"] is True

    # Select animated human model so Partition + Face Base ComboBoxes are populated and visible
    model_path = None
    for cand in (
        r"content\meshes\dynamic\human\34_han.model",
        r"content\meshes\dynamic\human\34_han_bandana.model",
    ):
        mi = client.call_tool_json("inspect_model", {"path": cand})
        if mi.get("ok") and mi.get("isAnimated"):
            model_path = cand
            break
    if not model_path:
        cands = client.call_tool_json("vfs_search_files", {"query": "human", "extension": ".model", "limit": 40})["items"]
        for m in cands:
            mi = client.call_tool_json("inspect_model", {"path": m["fullPath"]})
            if mi.get("ok") and mi.get("isAnimated"):
                model_path = m["fullPath"]
                break
    assert model_path is not None
    assert client.call_tool_json("vfs_select_file", {"path": model_path})["ok"] is True
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})
    client.call_tool_json("viewer_set_options", {"projection": "perspective", "preset": "iso", "play_anim": False})
    time.sleep(0.15)

    user32 = ctypes.windll.user32
    WM_CONTEXTMENU = 0x007B
    WM_KEYDOWN     = 0x0100
    WM_KEYUP       = 0x0101
    WM_MOUSEMOVE   = 0x0200
    WM_LBUTTONDOWN = 0x0201
    WM_LBUTTONUP   = 0x0202
    WM_RBUTTONDOWN = 0x0204
    WM_RBUTTONUP   = 0x0205
    MK_LBUTTON     = 0x0001
    MK_RBUTTON     = 0x0002
    MK_XBUTTON1    = 0x0020

    def lparam(x, y):
        return ((y & 0xFFFF) << 16) | (x & 0xFFFF)

    main_hwnd, rp_hwnd, tv_hwnd, motions_hwnd, combos = _find_gui_hwnds(proc.pid)

    # Identify the two Inspector ComboBox HWNDs (Partition & Face Base sit on the right half of MainForm)
    main_rc = wt.RECT()
    user32.GetWindowRect(main_hwnd, ctypes.byref(main_rc))
    mid_x = (main_rc.left + main_rc.right) // 2
    inspector_combos = [h for (h, rc) in combos if rc[0] > mid_x]
    assert len(inspector_combos) >= 2, f"Expected >=2 Inspector ComboBoxes, found {len(inspector_combos)}"

    # 1. Focus & capture handoff when right-clicking RenderPanel from unfocused Explorer / Motion Filter / Motions List
    for src_ctrl in ("filterableTreeView", "txtMotionFilter", "lstMdlPropMotions"):
        r_foc = client.call_tool_json("ui_interact", {"action": "click", "target": src_ctrl})
        assert r_foc["ok"] is True, f"Could not focus {src_ctrl}"
        time.sleep(0.05)

        user32.PostMessageW(rp_hwnd, WM_RBUTTONDOWN, MK_RBUTTON, lparam(220, 220))
        time.sleep(0.06)
        st_down = client.call_tool_json("app_get_state")["gui"]
        assert st_down["viewportFocused"] is True, f"RMB from {src_ctrl} failed to focus RenderPanel"
        assert st_down["viewportCaptured"] is True, f"RMB from {src_ctrl} failed to capture mouse on RenderPanel"
        assert st_down["flyModeActive"] is True, f"RMB from {src_ctrl} failed to activate fly mode"

        user32.PostMessageW(rp_hwnd, WM_RBUTTONUP, 0, lparam(220, 220))
        user32.PostMessageW(rp_hwnd, WM_CONTEXTMENU, rp_hwnd, lparam(220, 220))
        time.sleep(0.05)
        st_up = client.call_tool_json("app_get_state")["gui"]
        assert st_up["flyModeActive"] is False
        assert st_up["viewportCaptured"] is False
        assert st_up["viewportFocused"] is True, "WM_CONTEXTMENU stole focus from RenderPanel"

    # 2. Simultaneous RMB look (125Hz mouse move) + WASD fly (guards against WM_TIMER starvation & white-flash!)
    st0 = client.call_tool_json("app_get_state")["gui"]
    yaw0, pitch0 = st0["cameraYaw"], st0["cameraPitch"]
    pos0, tgt0 = st0["cameraPosition"], st0["cameraTarget"]
    fly_ticks0 = st0["flyTickCount"]
    rmb_looks0 = st0["rmbLookEventCount"]
    part_paint0 = st0["partitionComboPaintCount"]
    face_paint0 = st0["faceBaseComboPaintCount"]

    dirty_hits = {h: 0 for h in inspector_combos}
    user32.PostMessageW(rp_hwnd, WM_RBUTTONDOWN, MK_RBUTTON, lparam(200, 200))
    time.sleep(0.03)
    user32.PostMessageW(rp_hwnd, WM_KEYDOWN, ord("W"), 0)

    # Stream 55 WM_MOUSEMOVE events at ~125Hz (~440ms) with MK_RBUTTON held while W is held
    for step in range(1, 56):
        x = 200 + step * 3
        y = 200 + (step * 2) // 3
        # Include MK_XBUTTON1 on half the steps to prove bitwise button detection works even with extra mouse buttons!
        wp = MK_RBUTTON | (MK_XBUTTON1 if (step % 2 == 0) else 0)
        user32.PostMessageW(rp_hwnd, WM_MOUSEMOVE, wp, lparam(x, y))
        for ch in inspector_combos:
            ur = wt.RECT()
            if user32.GetUpdateRect(ch, ctypes.byref(ur), False):
                dirty_hits[ch] += 1
        time.sleep(0.008)

    st_mid = client.call_tool_json("app_get_state")["gui"]
    # Capture live window screenshot mid-RMB+WASD to check ComboBox pixels directly
    rmb_shot_path = ARTIFACTS_DIR / "06_rmb_wasd_mid_flight.png"
    res_rmb_shot = client.call_tool(
        "app_capture_screenshot",
        {"target": "window", "save_path": str(rmb_shot_path), "include_base64": True},
    )
    rmb_png = base64.b64decode(res_rmb_shot["content"][1]["data"])

    user32.PostMessageW(rp_hwnd, WM_KEYUP, ord("W"), 0)
    user32.PostMessageW(rp_hwnd, WM_RBUTTONUP, 0, lparam(365, 236))
    time.sleep(0.06)
    st_after_rmb = client.call_tool_json("app_get_state")["gui"]

    pos_move_rmb = sum((a - b) ** 2 for a, b in zip(st_mid["cameraPosition"], pos0)) ** 0.5
    tgt_move_rmb = sum((a - b) ** 2 for a, b in zip(st_mid["cameraTarget"], tgt0)) ** 0.5
    assert st_mid["flyModeActive"] is True
    assert st_mid["viewportFocused"] is True
    assert st_mid["viewportCaptured"] is True
    assert st_mid["rmbLookEventCount"] - rmb_looks0 >= 15, (
        f"RMB mouse-look did not process drag events: delta={st_mid['rmbLookEventCount'] - rmb_looks0}"
    )
    assert abs(st_mid["cameraYaw"] - yaw0) > 8.0, f"RMB drag did not rotate yaw: {yaw0} -> {st_mid['cameraYaw']}"
    assert abs(st_mid["cameraPitch"] - pitch0) > 2.5, f"RMB drag did not rotate pitch: {pitch0} -> {st_mid['cameraPitch']}"
    assert st_mid["flyTickCount"] - fly_ticks0 >= 5, (
        f"WASD fly ticks starved during 125Hz RMB drag: delta={st_mid['flyTickCount'] - fly_ticks0}"
    )
    assert pos_move_rmb > 0.15 and tgt_move_rmb > 0.15, (
        f"Camera did not fly on WASD while holding RMB: pos_move={pos_move_rmb:.4f}m tgt_move={tgt_move_rmb:.4f}m"
    )
    assert st_after_rmb["flyModeActive"] is False and st_after_rmb["viewportCaptured"] is False

    # Zero repaint storm on Partition & Face Base during RMB+WASD!
    assert st_mid["partitionComboPaintCount"] == part_paint0, (
        f"Partition ComboBox repainted {st_mid['partitionComboPaintCount'] - part_paint0}x during RMB+WASD!"
    )
    assert st_mid["faceBaseComboPaintCount"] == face_paint0, (
        f"Face Base ComboBox repainted {st_mid['faceBaseComboPaintCount'] - face_paint0}x during RMB+WASD!"
    )
    assert all(cnt == 0 for cnt in dirty_hits.values()), f"Inspector ComboBoxes dirtied during RMB+WASD: {dirty_hits}"

    # 3. Sustained WASD flight WITHOUT RMB: camera flies smoothly & ZERO repaints / ZERO white flash on Partition & Face Base
    part_paint1 = st_after_rmb["partitionComboPaintCount"]
    face_paint1 = st_after_rmb["faceBaseComboPaintCount"]
    pos1 = st_after_rmb["cameraPosition"]
    dirty_wasd = {h: 0 for h in inspector_combos}

    user32.PostMessageW(rp_hwnd, WM_KEYDOWN, ord("W"), 0)
    for _ in range(45):
        for ch in inspector_combos:
            ur = wt.RECT()
            if user32.GetUpdateRect(ch, ctypes.byref(ur), False):
                dirty_wasd[ch] += 1
        time.sleep(0.008)

    st_wasd = client.call_tool_json("app_get_state")["gui"]
    wasd_shot_path = ARTIFACTS_DIR / "07_wasd_only_mid_flight.png"
    res_wasd_shot = client.call_tool(
        "app_capture_screenshot",
        {"target": "window", "save_path": str(wasd_shot_path), "include_base64": True},
    )
    wasd_png = base64.b64decode(res_wasd_shot["content"][1]["data"])
    user32.PostMessageW(rp_hwnd, WM_KEYUP, ord("W"), 0)
    time.sleep(0.05)

    pos_move_wasd = sum((a - b) ** 2 for a, b in zip(st_wasd["cameraPosition"], pos1)) ** 0.5
    assert pos_move_wasd > 0.15, f"WASD without RMB did not fly: pos_move={pos_move_wasd:.4f}m"
    assert st_wasd["partitionComboPaintCount"] == part_paint1, (
        f"Partition ComboBox repainted {st_wasd['partitionComboPaintCount'] - part_paint1}x during WASD!"
    )
    assert st_wasd["faceBaseComboPaintCount"] == face_paint1, (
        f"Face Base ComboBox repainted {st_wasd['faceBaseComboPaintCount'] - face_paint1}x during WASD!"
    )
    assert all(cnt == 0 for cnt in dirty_wasd.values()), f"Inspector ComboBoxes dirtied during WASD: {dirty_wasd}"

    # 4. Pixel-level verification of both screenshots: ZERO bright white native Win32 border/button pixels on DarkComboBoxes!
    # Use Win32 screen rects relative to MainForm window top-left so non-client titlebar height is exact
    for shot_label, png_data in (("rmb_wasd", rmb_png), ("wasd_only", wasd_png)):
        _assert_non_blank_png(png_data, shot_label)
        for idx, (ch, rc) in enumerate([(h, r) for (h, r) in combos if r[0] > mid_x]):
            rel_rect = (rc[0] - main_rc.left, rc[1] - main_rc.top, rc[2] - main_rc.left, rc[3] - main_rc.top)
            _assert_combo_has_no_white_chrome(png_data, rel_rect, f"{shot_label}_inspector_combo_{idx}")


def test_live_gui_root_motion_modes_xform_and_smooth_timer(live_gui_mcp, game_dir: Path):
    """Verify exact curve duration, RootMotionMode UI cycling (Lock Root / Lock Pos / XForm), XForm world travel,
    root acceleration telemetry, and high-precision playback timer advancement with zero ComboBox flash."""
    client, proc, port = live_gui_mcp
    summ = client.call_tool_json("vfs_get_summary")
    if not summ.get("loaded") or str(game_dir).lower() not in (summ.get("rootPath") or "").lower():
        assert client.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})["ok"] is True

    model_path = None
    for cand in (
        r"content\meshes\dynamic\human\34_han.model",
        r"content\meshes\dynamic\human\34_han_bandana.model",
    ):
        mi = client.call_tool_json("inspect_model", {"path": cand})
        if mi.get("ok") and mi.get("isAnimated"):
            model_path = cand
            break
    if not model_path:
        pytest.skip("34_han model not available in test game archive")

    assert client.call_tool_json("vfs_select_file", {"path": model_path})["ok"] is True

    # Verify btnVpRigMenu exists in live WinForms tree & dropdown opens cleanly
    ui_tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
    controls = {}
    _collect_control_names(ui_tree, controls)
    assert "btnVpRigMenu" in controls, "Missing btnVpRigMenu viewport dropdown button"
    dd_rig = client.call_tool_json("ui_interact", {"action": "open_dropdown", "target": "btnVpRigMenu"})
    assert dd_rig["ok"] is True and dd_rig["visible"] is True and dd_rig["itemCount"] >= 4
    client.call_tool_json("ui_interact", {"action": "close_popups"})

    # Load m_free_walk_fwdr_l_l (120fps mocap with XForm) and pause at t=0
    v0 = client.call_tool_json(
        "viewer_set_options",
        {"motion_name": "m_free_walk_fwdr_l_l", "play_anim": False, "anim_time": 0.0, "root_motion_mode": "raw"},
    )
    assert v0["ok"] is True
    assert v0["hasMotionXForm"] is True
    assert v0["rootMotionMode"] == "raw"
    assert abs(v0["animDuration"] - 1.525) < 0.005, f"Expected exact 120fps curve duration ~1.525s, got {v0['animDuration']}"

    # Inspect raw curves & XForm metadata
    curves = client.call_tool_json("inspect_motion_curves", {"motion_index": v0["motionIndex"], "bone_filter": "bip01"})
    assert curves["ok"] is True
    assert curves["hasXFormCurve"] is True
    assert curves["curveMaxTimeSeconds"] < curves["headerDurationSeconds"]
    assert curves["xform"]["totalTravelMeters"] > 1.0

    # Real UI cycling of btnVpLockRoot: raw -> lock_full -> lock_pos -> raw
    r1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpLockRoot"})
    assert r1["ok"] is True and r1["rootMotionMode"] == "lock_full" and r1["lockRootMotion"] is True
    r2 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpLockRoot"})
    assert r2["ok"] is True and r2["rootMotionMode"] == "lock_pos" and r2["lockRootMotion"] is True
    r3 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpLockRoot"})
    assert r3["ok"] is True and r3["rootMotionMode"] == "raw" and r3["lockRootMotion"] is False

    # Real UI click on btnVpXForm -> enables ApplyXForm world root travel
    rx1 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpXForm"})
    assert rx1["ok"] is True and rx1["rootMotionMode"] == "xform" and rx1["lockRootMotion"] is False

    client.call_tool_json("viewer_set_options", {"anim_time": 0.0})
    bm_t0 = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "0"})
    p0 = bm_t0["bones"][0]["worldPos"]
    client.call_tool_json("viewer_set_options", {"anim_time": 1.45})
    bm_t1 = client.call_tool_json("inspect_bone_metrics", {"bone_filter": "0"})
    p1 = bm_t1["bones"][0]["worldPos"]
    assert "linAccelMps2" in bm_t1["bones"][0]
    travel_m = sum((a - b) ** 2 for a, b in zip(p1, p0)) ** 0.5
    assert travel_m > 0.85, f"ApplyXForm did not move bip01 through world space: travel={travel_m:.3f}m"

    # Toggle btnVpXForm OFF -> back to raw
    rx0 = client.call_tool_json("ui_interact", {"action": "click", "target": "btnVpXForm"})
    assert rx0["ok"] is True and rx0["rootMotionMode"] == "raw"

    # Analyze animation telemetry: root accel, loop seam, XForm flags
    an = client.call_tool_json("analyze_animation", {"motion_name": "free_walk_slow_fwd_0", "partition_mode": "auto"})
    assert an["ok"] is True and an["isXFormMotion"] is True
    assert an["summary"]["criticalCount"] == 0
    assert an["summary"]["maxRootAccelMps2"] < 5.0, f"End-of-loop freeze accel regression: {an['summary']['maxRootAccelMps2']}"
    assert "loopSeamPosMm" in an["summary"]

    # High-precision playback timer test + zero ComboBox repaint flash during active playback
    client.call_tool_json("ui_interact", {"action": "click", "target": "btnTabMotions"})
    st_pre = client.call_tool_json("viewer_set_options", {"anim_time": 0.0, "anim_speed": 1.0, "play_anim": True})
    assert st_pre["playingAnim"] is True
    p_cnt0 = st_pre["partitionComboPaintCount"]
    f_cnt0 = st_pre["faceBaseComboPaintCount"]
    time.sleep(0.35)
    st_post = client.call_tool_json("app_get_state")["gui"]
    st_stop = client.call_tool_json("viewer_set_options", {"play_anim": False})
    assert st_post["playingAnim"] is True
    assert 0.15 < st_stop["animTime"] < 0.75, f"High-precision playback timer did not advance smoothly: {st_stop['animTime']}s"
    assert st_post["partitionComboPaintCount"] == p_cnt0, "Partition ComboBox flashed during animation playback!"
    assert st_post["faceBaseComboPaintCount"] == f_cnt0, "Face Base ComboBox flashed during animation playback!"


def test_live_gui_fast_wm_close_and_virtual_localization(game_dir: Path):
    """Regression test for PC lag on WM_CLOSE (lazy TreeView + virtual ListView + clean DX11 teardown)."""
    m2033 = Path(r"D:\Games\Metro 2033 Redux")
    target_game = m2033 if (m2033 / "content.vfx").exists() else game_dir

    user32 = ctypes.windll.user32
    kernel32 = ctypes.windll.kernel32

    class FILETIME(ctypes.Structure):
        _fields_ = [("dwLowDateTime", wt.DWORD), ("dwHighDateTime", wt.DWORD)]

    def get_kernel_ms(pid):
        h = kernel32.OpenProcess(0x0400, False, pid)
        if not h:
            return 0.0
        try:
            ct, et, kt, ut = FILETIME(), FILETIME(), FILETIME(), FILETIME()
            kernel32.GetProcessTimes(h, ctypes.byref(ct), ctypes.byref(et), ctypes.byref(kt), ctypes.byref(ut))
            return ((kt.dwHighDateTime << 32) | kt.dwLowDateTime) / 10000.0
        finally:
            kernel32.CloseHandle(h)

    port = find_free_port()
    proc = subprocess.Popen(
        [str(METROEX_EXE), "--mcp", "--mcp-port", str(port)],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        for _ in range(60):
            try:
                if requests.get(f"http://127.0.0.1:{port}/health", timeout=0.5).status_code == 200:
                    break
            except Exception:
                pass
            time.sleep(0.1)

        client = HttpMcpClient(f"http://127.0.0.1:{port}")
        client.initialize()

        t_open0 = time.perf_counter()
        opened = client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
        t_open = time.perf_counter() - t_open0
        assert opened["ok"] is True
        assert opened["summary"]["singleVfx"] is False
        assert t_open < 6.0, f"Lazy game folder open took too long: {t_open:.2f}s"

        # Cycle textures, models, and a full .lng localization
        texs = client.call_tool_json("vfs_search_files", {"extension": ".512c", "limit": 5})["items"]
        for t in texs:
            client.call_tool_json("vfs_select_file", {"path": t["fullPath"]})

        mdls = client.call_tool_json("vfs_search_files", {"extension": ".model", "limit": 5})["items"]
        for m in mdls:
            client.call_tool_json("vfs_select_file", {"path": m["fullPath"]})

        locs = client.call_tool_json("vfs_search_files", {"extension": ".lng", "limit": 1})["items"]
        assert len(locs) == 1
        t_loc0 = time.perf_counter()
        sel_loc = client.call_tool_json("vfs_select_file", {"path": locs[0]["fullPath"]})
        t_loc = time.perf_counter() - t_loc0
        assert sel_loc["ok"] is True and sel_loc["activePanel"] == "Localization"
        assert t_loc < 1.5, f"VirtualMode localization load too slow: {t_loc:.2f}s"

        # Find main window HWND and post WM_CLOSE (exact X-button close)
        found = []
        WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
        def cb(h, lp):
            p = ctypes.c_ulong()
            user32.GetWindowThreadProcessId(h, ctypes.byref(p))
            if p.value == proc.pid and user32.IsWindowVisible(h):
                ln = user32.GetWindowTextLengthW(h)
                if ln > 0:
                    buf = ctypes.create_unicode_buffer(ln + 1)
                    user32.GetWindowTextW(h, buf, ln + 1)
                    if "MetroEX" in buf.value:
                        found.append(h)
                        return False
            return True
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        assert len(found) == 1, "Could not find visible MetroEX main window"

        k_before = get_kernel_ms(proc.pid)
        t_close0 = time.perf_counter()
        user32.PostMessageW(found[0], 0x0010, 0, 0)

        k_last = k_before
        while proc.poll() is None and (time.perf_counter() - t_close0) < 10.0:
            k_cur = get_kernel_ms(proc.pid)
            if k_cur > k_last:
                k_last = k_cur
            time.sleep(0.02)
        close_wall = time.perf_counter() - t_close0
        close_kernel = k_last - k_before

        assert proc.poll() == 0, f"MetroEX did not exit cleanly (rc={proc.poll()})"
        assert close_wall < 1.5, f"WM_CLOSE wall time regression: {close_wall:.3f}s"
        assert close_kernel < 250.0, f"WM_CLOSE win32k kernel CPU regression: {close_kernel:.0f}ms"
    finally:
        if proc.poll() is None:
            proc.kill()
