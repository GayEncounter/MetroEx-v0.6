"""Tier 2: End-to-End Headless Functional Parity Tests via MetroEX --mcp-stdio.

Verifies 100% of MetroEX core features against real Metro Last Light Redux archives:
- Game folder & single VFX loading + databases
- Directory listing & search
- Raw file & config.bin chunk extraction
- Textures (normal + crunched): DDS, Legacy DDS, TGA, PNG
- Models (static & animated Redux): OBJ (+MTL), FBX (+skeleton, combined anims, separate @anim.fbx, single motion)
- Sounds (.vba): OGG & WAV
- Localization (.lng): Excel 2003 XML export + round-trip back to .lng
- Batch folder export (raw + conversion)
- Deep binary asset inspectors (model subchunks, motion curves, textures, config.bin, sound, localization)
- Tools: texture conversion (PNG -> Metro), archive creation & modification
"""

import json
import struct
from pathlib import Path

from PIL import Image
import pytest


def test_mcp_protocol_catalog_and_resources(stdio_mcp):
    tools_resp = stdio_mcp.request("tools/list")
    tools = tools_resp["result"]["tools"]
    names = {t["name"] for t in tools}
    expected = {
        "app_get_state",
        "app_get_logs",
        "app_get_ui_tree",
        "app_capture_screenshot",
        "ui_interact",
        "vfs_open_game_folder",
        "vfs_open_vfx",
        "vfs_get_summary",
        "vfs_list_dir",
        "vfs_search_files",
        "vfs_select_file",
        "inspect_model",
        "inspect_motion_curves",
        "analyze_animation",
        "audit_model_animations",
        "inspect_bone_metrics",
        "inspect_facefx",
        "inspect_texture",
        "inspect_config_bin",
        "inspect_localization",
        "inspect_sound",
        "viewer_set_options",
        "settings_get",
        "settings_update",
        "export_asset",
        "tool_convert_texture",
        "tool_convert_localization",
        "tool_create_archive",
        "tool_modify_archive",
    }
    assert expected.issubset(names), f"Missing MCP tools: {expected - names}"

    res_list = stdio_mcp.request("resources/list")["result"]["resources"]
    uris = {r["uri"] for r in res_list}
    assert {"metroex://state", "metroex://logs/recent", "metroex://vfs/summary"}.issubset(uris)

    state_res = stdio_mcp.request("resources/read", {"uri": "metroex://state"})["result"]["contents"][0]
    state = json.loads(state_res["text"])
    assert state["mode"] == "headless"


def test_open_single_vfx_and_game_folder(stdio_mcp, game_dir: Path):
    # 1. Open single VFX
    r1 = stdio_mcp.call_tool_json("vfs_open_vfx", {"path": str(game_dir / "content.vfx")})
    assert r1["ok"] is True
    assert r1["summary"]["loaded"] is True
    assert r1["summary"]["gameVersion"] == "Redux (2033 / Last Light)"
    assert r1["summary"]["totalFiles"] > 50000

    # 2. Open full game folder
    r2 = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})
    assert r2["ok"] is True
    summary = r2["summary"]
    assert summary["loaded"] is True
    assert summary["gameVersion"] == "Redux (2033 / Last Light)"
    assert summary["hasConfigsDatabase"] is True
    assert summary["configsDatabaseCount"] > 0

    # 3. Root dir listing
    root_dir = stdio_mcp.call_tool_json("vfs_list_dir", {"path": ""})
    assert root_dir["ok"] is True
    item_names = {it["name"] for it in root_dir["items"]}
    assert "content" in item_names


def test_config_bin_inspect_and_chunk_extract(stdio_mcp, tmp_path: Path):
    cfg = stdio_mcp.call_tool_json("inspect_config_bin", {"limit": 20})
    assert cfg["ok"] is True
    assert cfg["totalEntries"] > 0
    first = cfg["entries"][0]
    assert first["length"] > 0

    out_chunk = tmp_path / "cfg_chunk.bin"
    exp = stdio_mcp.call_tool_json(
        "export_asset",
        {
            "vfs_path": "content\\config.bin",
            "output_path": str(out_chunk),
            "format": "raw",
            "custom_offset": first["offset"],
            "custom_length": first["length"],
        },
    )
    assert exp["ok"] is True
    assert out_chunk.exists()
    assert out_chunk.stat().st_size == first["length"]


def test_textures_inspect_and_export_all_formats(stdio_mcp, tmp_path: Path):
    # Find a .512 or .512c texture in Metro Last Light Redux
    search_c = stdio_mcp.call_tool_json("vfs_search_files", {"extension": ".512c", "limit": 10})
    search_raw = stdio_mcp.call_tool_json("vfs_search_files", {"extension": ".512", "limit": 10})

    candidates = search_c["items"] + search_raw["items"]
    assert len(candidates) > 0, "Expected at least one .512/.512c texture in Redux archive"

    tested_any = False
    for item in candidates[:6]:
        tex_path = item["fullPath"]
        info = stdio_mcp.call_tool_json("inspect_texture", {"path": tex_path})
        if not info.get("ok"):
            continue
        assert info["width"] == 512 and info["height"] == 512

        # Export DDS, Legacy DDS, TGA, PNG
        for fmt, ext in [("dds", ".dds"), ("legacy_dds", "_legacy.dds"), ("tga", ".tga"), ("png", ".png")]:
            out_file = tmp_path / f"tex_{fmt}{ext}"
            exp = stdio_mcp.call_tool_json(
                "export_asset",
                {"vfs_path": tex_path, "output_path": str(out_file), "format": fmt},
            )
            assert exp["ok"] is True
            assert out_file.exists() and out_file.stat().st_size > 128

            raw = out_file.read_bytes()
            if fmt == "dds":
                assert raw[:4] == b"DDS "
                # Verify Redux DX10 DDS carries genuine BC1(71) or BC3(77) format, never mislabeled BC7(98)
                dxgi_fmt = struct.unpack_from("<I", raw, 128)[0]
                assert dxgi_fmt in (71, 77), f"Unexpected Redux DDS DXGI format {dxgi_fmt} for {tex_path}"
            elif fmt == "legacy_dds":
                assert raw[:4] == b"DDS "
            elif fmt == "png":
                assert raw[:8] == b"\x89PNG\r\n\x1a\n"
                with Image.open(out_file) as im:
                    assert im.size == (512, 512)
            elif fmt == "tga":
                with Image.open(out_file) as im:
                    assert im.size == (512, 512)

        tested_any = True
        break

    assert tested_any, "Failed to inspect & export any Redux texture"


def test_models_static_and_animated_inspect_and_export(stdio_mcp, tmp_path: Path):
    # Search for models; find both a static and an animated model
    models = stdio_mcp.call_tool_json("vfs_search_files", {"extension": ".model", "limit": 120})["items"]
    assert len(models) > 0

    static_path = None
    animated_path = None
    animated_info = None

    # Look specifically for weapon/character models for animated ones
    anim_candidates = stdio_mcp.call_tool_json("vfs_search_files", {"query": "weapons", "extension": ".model", "limit": 40})["items"]
    for m in anim_candidates + models:
        p = m["fullPath"]
        info = stdio_mcp.call_tool_json("inspect_model", {"path": p})
        if not info.get("ok") or info["totalVertices"] == 0:
            continue
        if info["isAnimated"] and len(info["motions"]) > 0 and animated_path is None:
            animated_path = p
            animated_info = info
        elif not info["isAnimated"] and static_path is None:
            static_path = p
        if static_path and animated_path:
            break

    assert static_path is not None, "Expected to find a static .model"
    assert animated_path is not None and animated_info is not None, "Expected to find an animated .model with motions"

    # Verify deep model inspection fields
    assert len(animated_info["rawSubchunks"]) > 0
    assert animated_info["skeleton"] is not None
    assert animated_info["skeleton"]["numBones"] > 0

    # Deep motion curve inspection on motion 0
    curves = stdio_mcp.call_tool_json(
        "inspect_motion_curves",
        {"path": animated_path, "motion_index": 0, "max_samples": 4},
    )
    assert curves["ok"] is True
    assert curves["isRedux"] is True
    assert curves["numFrames"] > 0
    assert "anomaliesSummary" in curves
    assert curves["anomaliesSummary"]["totalNanPoints"] == 0
    assert curves["anomaliesSummary"]["totalUnnormalizedQuats"] == 0

    # Export static model as OBJ + check valid geometry & MTL
    obj_out = tmp_path / "static_test.obj"
    exp_obj = stdio_mcp.call_tool_json(
        "export_asset",
        {"vfs_path": static_path, "output_path": str(obj_out), "format": "obj", "exclude_collision": True},
    )
    assert exp_obj["ok"] is True
    assert obj_out.exists()
    obj_text = obj_out.read_text(encoding="utf-8", errors="ignore")
    assert "v " in obj_text and "f " in obj_text
    assert (tmp_path / "static_test.mtl").exists()

    # Export animated model as FBX (with combined animations)
    fbx_out = tmp_path / "anim_combined.fbx"
    exp_fbx = stdio_mcp.call_tool_json(
        "export_asset",
        {
            "vfs_path": animated_path,
            "output_path": str(fbx_out),
            "format": "fbx",
            "save_with_anims": True,
            "anims_separate": False,
            "save_with_textures": False,
            "exclude_collision": True,
        },
    )
    assert exp_fbx["ok"] is True
    assert fbx_out.exists() and fbx_out.stat().st_size > 1024
    assert b"Kaydara FBX Binary" in fbx_out.read_bytes()[:64]

    # Export single motion as FBX
    mot_out = tmp_path / "single_motion.fbx"
    exp_mot = stdio_mcp.call_tool_json(
        "export_asset",
        {
            "vfs_path": animated_path,
            "output_path": str(mot_out),
            "format": "motion_fbx",
            "motion_index": 0,
        },
    )
    assert exp_mot["ok"] is True
    assert mot_out.exists() and b"Kaydara FBX Binary" in mot_out.read_bytes()[:64]


def test_sound_inspect_and_export_ogg_wav(stdio_mcp, tmp_path: Path):
    sounds = stdio_mcp.call_tool_json("vfs_search_files", {"extension": ".vba", "limit": 10})["items"]
    assert len(sounds) > 0
    snd_path = sounds[0]["fullPath"]

    info = stdio_mcp.call_tool_json("inspect_sound", {"path": snd_path})
    assert info["ok"] is True
    assert info["channels"] >= 1
    assert info["sampleRate"] > 0
    assert info["durationSeconds"] > 0.0

    ogg_out = tmp_path / "test_sound.ogg"
    exp_ogg = stdio_mcp.call_tool_json("export_asset", {"vfs_path": snd_path, "output_path": str(ogg_out), "format": "ogg"})
    assert exp_ogg["ok"] is True
    assert ogg_out.read_bytes()[:4] == b"OggS"

    wav_out = tmp_path / "test_sound.wav"
    exp_wav = stdio_mcp.call_tool_json("export_asset", {"vfs_path": snd_path, "output_path": str(wav_out), "format": "wav"})
    assert exp_wav["ok"] is True
    wav_hdr = wav_out.read_bytes()[:12]
    assert wav_hdr[:4] == b"RIFF" and wav_hdr[8:12] == b"WAVE"


def test_localization_export_and_roundtrip(stdio_mcp, tmp_path: Path):
    locs = stdio_mcp.call_tool_json("vfs_search_files", {"extension": ".lng", "limit": 10})["items"]
    assert len(locs) > 0
    loc_path = locs[0]["fullPath"]

    info = stdio_mcp.call_tool_json("inspect_localization", {"path": loc_path, "limit": 15})
    assert info["ok"] is True
    assert info["totalStrings"] > 0

    xml_out = tmp_path / "loc.xml"
    exp = stdio_mcp.call_tool_json("export_asset", {"vfs_path": loc_path, "output_path": str(xml_out), "format": "excel_xml"})
    assert exp["ok"] is True
    xml_text = xml_out.read_text(encoding="utf-8", errors="ignore")
    assert "Workbook" in xml_text

    # Convert XML back into .lng via ToolsService
    lng_out = tmp_path / "loc_rebuilt.lng"
    conv = stdio_mcp.call_tool_json("tool_convert_localization", {"xml_path": str(xml_out), "output_lng_path": str(lng_out)})
    assert conv["ok"] is True
    assert lng_out.exists() and lng_out.stat().st_size > 16


def test_batch_folder_export_and_archive_tools(stdio_mcp, tmp_path: Path):
    # Find a small folder (localization folder usually has ~10-20 files)
    loc_list = stdio_mcp.call_tool_json("vfs_list_dir", {"path": "content\\localization"})
    assert loc_list["ok"] is True and loc_list["total"] > 0

    raw_dir = tmp_path / "batch_raw"
    exp_raw = stdio_mcp.call_tool_json(
        "export_asset",
        {"vfs_path": "content\\localization", "output_path": str(raw_dir), "format": "folder_raw"},
    )
    assert exp_raw["ok"] is True
    assert exp_raw["filesProcessed"] >= 1

    conv_dir = tmp_path / "batch_conv"
    exp_conv = stdio_mcp.call_tool_json(
        "export_asset",
        {"vfs_path": "content\\localization", "output_path": str(conv_dir), "format": "folder_convert"},
    )
    assert exp_conv["ok"] is True
    assert exp_conv["filesProcessed"] == exp_raw["filesProcessed"]

    # Tool: convert PNG -> Metro texture
    img_path = tmp_path / "sample_tex.png"
    Image.new("RGBA", (512, 512), (232, 145, 45, 255)).save(img_path)
    conv_tex = stdio_mcp.call_tool_json("tool_convert_texture", {"input_path": str(img_path)})
    assert conv_tex["ok"] is True
    assert len(conv_tex["outputFiles"]) >= 1

    # Tool: create & modify synthetic VFX archive
    content_dir = tmp_path / "mod_src" / "content"
    (content_dir / "scripts").mkdir(parents=True)
    (content_dir / "scripts" / "hello.txt").write_bytes(b"METRO_ARCHIVE_V1")

    vfx_out = tmp_path / "custom_patch.vfx"
    created = stdio_mcp.call_tool_json("tool_create_archive", {"content_dir": str(content_dir), "output_vfx_path": str(vfx_out)})
    assert created["ok"] is True
    assert vfx_out.exists() and (tmp_path / "custom_patch.vfs0").exists()

    (content_dir / "scripts" / "hello.txt").write_bytes(b"METRO_ARCHIVE_V2_MODIFIED")
    modified = stdio_mcp.call_tool_json(
        "tool_modify_archive",
        {"content_dir": str(content_dir), "target_vfx_path": str(vfx_out), "vfs_blob_name": "custom_mod.vfs0"},
    )
    assert modified["ok"] is True
    assert (tmp_path / "custom_mod.vfs0").exists()


def test_settings_and_logs(stdio_mcp):
    settings = stdio_mcp.call_tool_json("settings_get")
    assert "extraction" in settings and "mcp" in settings and "ui" in settings

    updated = stdio_mcp.call_tool_json("settings_update", {"texture_format": "Png", "save": False})
    assert updated["extraction"]["textureFormat"] == "Png"

    logs = stdio_mcp.call_tool_json("app_get_logs", {"limit": 50})
    assert logs["count"] > 0

    warn_logs = stdio_mcp.call_tool_json("app_get_logs", {"min_level": "Warning", "limit": 50})
    for entry in warn_logs["entries"]:
        assert entry["level"] in ("Warning", "Error")


def test_redux_texture_db_and_surface_set_export(stdio_mcp, tmp_path: Path):
    """Verify Redux per-texture .bin database support and surface set export."""
    search = stdio_mcp.call_tool_json("vfs_search_files", {"query": "wpn", "extension": ".1024", "limit": 20})
    if not search["items"]:
        search = stdio_mcp.call_tool_json("vfs_search_files", {"query": "", "extension": ".512", "limit": 20})
    assert len(search["items"]) > 0

    albedo_path = None
    for item in search["items"]:
        info = stdio_mcp.call_tool_json("inspect_texture", {"path": item["fullPath"]})
        if info.get("ok") and info.get("inTexturesDatabase") and info.get("isAlbedo") and info.get("surfaceSet", {}).get("bump"):
            albedo_path = item["fullPath"]
            break
    assert albedo_path is not None, "Redux TextureDB (.bin) did not identify any albedo texture with bump map"

    out_dir = tmp_path / "surface_set_redux"
    out_dir.mkdir()
    exp = stdio_mcp.call_tool_json(
        "export_asset",
        {"vfs_path": albedo_path, "output_path": str(out_dir), "format": "surface_set"},
    )
    assert exp["ok"] is True
    assert len(exp["writtenFiles"]) >= 2, f"Expected albedo + bump files, got {exp['writtenFiles']}"


def _find_human_character_model_headless(stdio_mcp):
    """Prefer Metro 2033 Redux 34_han_bandana.model, falling back to any human model with skeleton & motions."""
    preferred = r"content\meshes\dynamic\human\34_han_bandana.model"
    info = stdio_mcp.call_tool_json("inspect_model", {"path": preferred})
    if info.get("ok") and info.get("isAnimated") and len(info.get("motions", [])) > 10:
        return preferred, info, True

    candidates = stdio_mcp.call_tool_json(
        "vfs_search_files", {"query": "human", "extension": ".model", "limit": 60}
    )["items"]
    for item in candidates:
        p = item["fullPath"]
        mi = stdio_mcp.call_tool_json("inspect_model", {"path": p})
        if mi.get("ok") and mi.get("isAnimated") and len(mi.get("motions", [])) >= 20:
            return p, mi, False
    pytest.fail("Could not find any animated human .model for animation studio MCP tests")


def test_animation_studio_new_mcp_tools_headless(stdio_mcp, tmp_path: Path):
    """Verify analyze_animation, audit_model_animations, inspect_bone_metrics, and inspect_facefx in headless stdio mode."""
    model_path, model_info, is_han = _find_human_character_model_headless(stdio_mcp)
    motions = model_info["motions"]
    assert len(motions) > 10

    # Pick mili_attack_left_3 when available, else first body motion
    motion_arg = {"motion_name": "mili_attack_left_3"} if is_han else {"motion_index": 0}

    # 1. analyze_animation (auto vs raw + include_frames + BlackBox JSONL)
    frame_jsonl = tmp_path / "single_frames.jsonl"
    an_auto = stdio_mcp.call_tool_json(
        "analyze_animation",
        {
            "path": model_path,
            **motion_arg,
            "partition_mode": "auto",
            "include_frames": True,
            "jsonl_out_path": str(frame_jsonl),
        },
    )
    assert an_auto["ok"] is True
    assert an_auto["sampledFrames"] >= 2
    assert len(an_auto["frames"]) == an_auto["sampledFrames"]
    assert an_auto["jsonlWritten"] is True and frame_jsonl.exists()
    jsonl_lines = [ln for ln in frame_jsonl.read_text(encoding="utf-8").splitlines() if ln.strip()]
    assert len(jsonl_lines) == an_auto["sampledFrames"]
    assert "rootStepM" in json.loads(jsonl_lines[0])

    if is_han:
        assert an_auto["resolvedPartitionName"] == "default"
        assert an_auto["summary"]["criticalCount"] == 0
        assert an_auto["summary"]["maxRootStepM"] < 0.08
        assert an_auto["summary"]["faceMeanBindDeltaMm"] < 0.01
        assert "ROOT_TELEPORT" not in an_auto["anomalyCountsByCode"]
        assert "FACE_OFFSET_MISMATCH" not in an_auto["anomalyCountsByCode"]

        an_raw = stdio_mcp.call_tool_json(
            "analyze_animation",
            {"path": model_path, "motion_name": "mili_attack_left_3", "partition_mode": "raw"},
        )
        assert an_raw["ok"] is True
        assert an_raw["summary"]["faceMeanBindDeltaMm"] > 15.0
        assert "FACE_OFFSET_MISMATCH" in an_raw["anomalyCountsByCode"]

        an_face = stdio_mcp.call_tool_json(
            "analyze_animation",
            {"path": model_path, "motion_name": "face_idle_0", "partition_mode": "auto"},
        )
        assert an_face["ok"] is True
        assert an_face["resolvedPartitionName"] == "head"
        assert an_face["summary"]["criticalCount"] == 0
        face_bones_max_mm = max(
            (b["maxBindDeltaMm"] for b in an_face["bones"] if b["section"] == "Face"),
            default=0.0,
        )
        assert face_bones_max_mm < 60.0, f"face_idle_0 facial bone exploded: {face_bones_max_mm:.1f}mm"

    # 2. audit_model_animations (fast stack-local batch audit + JSONL)
    batch_jsonl = tmp_path / "batch_audit.jsonl"
    audit = stdio_mcp.call_tool_json(
        "audit_model_animations",
        {
            "path": model_path,
            "partition_mode": "auto",
            "offset": 0,
            "limit": 25,
            "top_k": 10,
            "jsonl_out_path": str(batch_jsonl),
        },
    )
    assert audit["ok"] is True
    assert audit["auditedMotions"] == 25
    assert audit["failedLoadMotions"] == 0
    assert isinstance(audit["anomalyCountsByCode"], dict)
    assert isinstance(audit["topAnomalousMotions"], list)
    assert audit["jsonlWritten"] is True and batch_jsonl.exists()
    assert len([ln for ln in batch_jsonl.read_text(encoding="utf-8").splitlines() if ln.strip()]) == 25

    # 3. inspect_bone_metrics (headless face section filter + procedural driven twist bone check)
    bm_face = stdio_mcp.call_tool_json(
        "inspect_bone_metrics",
        {
            "path": model_path,
            **motion_arg,
            "time_sec": 0.4,
            "section_filter": "face",
            "partition_mode": "auto",
        },
    )
    assert bm_face["ok"] is True
    assert bm_face["source"] == "headless"
    if is_han:
        assert bm_face["returnedBones"] == 42
        for b in bm_face["bones"]:
            assert b["section"] == "Face"
            assert b["bindDeltaMm"] < 0.01
            assert b["maskedByPartition"] is True
            assert "default" in b["partitionWeights"] and "head" in b["partitionWeights"]

        bm_twist = stdio_mcp.call_tool_json(
            "inspect_bone_metrics",
            {
                "path": model_path,
                "motion_name": "mili_attack_left_3",
                "time_sec": 0.5,
                "bone_filter": "bip01_l_foretwist",
                "partition_mode": "auto",
                "eval_driven_bones": True,
            },
        )
        assert bm_twist["ok"] is True and bm_twist["returnedBones"] == 1
        assert bm_twist["bones"][0]["drivenByProcedural"] is True

    # 4. inspect_facefx (auto-discovered from skeleton + anim filter)
    ffx = stdio_mcp.call_tool_json(
        "inspect_facefx",
        {"path": model_path, "anim_filter": "khan_04" if is_han else "", "limit": 20},
    )
    assert ffx["ok"] is True
    assert ffx["numMasterBones"] >= 40
    assert ffx["matchedSkeletonBones"] >= 40
    assert ffx["numAnims"] > 100
    assert len(ffx["availableLanguages"]) >= 1
    assert len(ffx["masterBones"]) == ffx["numMasterBones"]
    if is_han:
        assert ffx["matchedAnims"] >= 1
        assert any("khan_04" in a["name"].lower() for a in ffx["anims"])
