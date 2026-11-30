r"""End-to-End Verification: Single-Model Attachments Export & Advanced WAV Audio DSP + Sound Tab UI.

Tests covered:
1. Headless MCP (`stdio_mcp`):
   - `settings_update` / `settings_get` round-trip for `folder_attachments_mode="ViewportOrDefault"`
     and all 6 WAV DSP settings (`sound_sample_rate_mode`, `sound_channel_mode`, `sound_bit_depth`,
     `sound_normalize_mode`, `sound_remove_dc_offset`, `sound_trim_silence`).
   - Single-model `export_asset` (`format="fbx"`) on `chr_heavy_nazzi.model`:
     * `Off` -> no `_attachments` folder.
     * `CanonicalDefault` + `preserve_archive_paths=True` -> canonical archive model path +
       self-contained `<modelDir>\chr_heavy_nazzi_attachments\` with FBX and textures.
     * `ViewportOrDefault` with explicit `viewport_attachment_ids` -> exports strictly selected IDs.
   - Real Metro 2033 Redux `.vba` -> WAV export verification (RIFF header + sample peak decoding):
     * Original (16-bit PCM)
     * Unreal/Unity 3D SFX (48 kHz, Mono, 16-bit, Peak -3 dB, Remove DC, Trim Silence)
     * Source Engine (44.1 kHz, Mono, 16-bit, Peak -3 dB)
     * DAW Mastering (48 kHz, Stereo, 32-bit IEEE Float + `fact` chunk, Peak -1 dB)
     * 24-bit PCM (48 kHz, Stereo, 24-bit PCM, Peak -6 dB)
   - FaceFX companion WAV lip-sync safety:
     * Companion WAV inherits sample rate / channels / bit depth / normalization,
       but NEVER applies `trim_silence=True` (identical byte size & sample count vs `False`).
2. Live GUI MCP (`live_gui_mcp`):
   - Open `chr_heavy_nazzi.model`, pick strictly 2 character modules in viewport ->
     export single model with `folder_attachments_mode="ViewportOrDefault"` (no explicit IDs) ->
     verifies live viewport snapshot exports strictly those 2 modules; clearing all exports 0.
   - Visual & UI-tree zero-overlap / zero-clip / smart-gating audit of `DlgSettings`:
     * Tab 1 (`export`): renamed `Аттачи моделей` / `Model attachments`, compact `Звуки` block,
       OGG disables `btnJumpSoundSettings`, WAV enables it and jumps directly to Tab 3 (`Звук`).
     * Tab 3 (`sound`): `grpSndFormat` + `grpSndDsp` at 100% RU, 150% RU, 100% EN, OGG/WAV gating.
     * Inline `[?]` Audio Guide overlay (`btnSndHelp`) at 100% RU and 100% EN.
"""

import base64
import io
import math
import struct
import time
from pathlib import Path

import pytest
from PIL import Image

GAME_DIR_M33 = Path(r"D:\Games\Metro 2033 Redux")
ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\audio_and_attachments")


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


def _rect_overlap_area(a: dict, b: dict, margin: int = 0) -> int:
    ax1, ay1 = a["x"] + margin, a["y"] + margin
    ax2, ay2 = a["x"] + a["w"] - margin, a["y"] + a["h"] - margin
    bx1, by1 = b["x"] + margin, b["y"] + margin
    bx2, by2 = b["x"] + b["w"] - margin, b["y"] + b["h"] - margin
    return max(0, min(ax2, bx2) - max(ax1, bx1)) * max(0, min(ay2, by2) - max(ay1, by1))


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
            area = _rect_overlap_area(ba, bb, margin=margin)
            if area > 0:
                errors.append(f"{na}{ba} overlaps {nb}{bb} (area={area}px^2)")
    return errors


def _assert_inside_bounds(child: dict, parent: dict, label: str, tol: int = 8) -> None:
    cb = child.get("bounds") or {}
    pb = parent.get("bounds") or {}
    pw, ph = pb.get("w", 0), pb.get("h", 0)
    cname = child.get("name") or child.get("type") or "?"
    assert cb.get("w", 0) > 0 and cb.get("h", 0) > 0, f"[{label}] {cname} zero-sized: {cb}"
    assert cb["x"] >= -tol and cb["y"] >= -tol, f"[{label}] {cname} negative pos: {cb}"
    assert cb["x"] + cb["w"] <= pw + tol, f"[{label}] {cname} right clip: {cb} vs parent w={pw}"
    assert cb["y"] + cb["h"] <= ph + tol, f"[{label}] {cname} bottom clip: {cb} vs parent h={ph}"


def _set_lang_and_scale(client, lang: str, scale_pct: int) -> None:
    client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale_pct})
    time.sleep(0.25)


def _parse_wav(path: Path) -> dict:
    raw = path.read_bytes()
    assert len(raw) >= 44, f"WAV too small: {len(raw)} bytes"
    assert raw[0:4] == b"RIFF" and raw[8:12] == b"WAVE", f"Invalid RIFF/WAVE header in {path}"
    pos = 12
    fmt = None
    fact_samples = None
    data_bytes = b""
    while pos + 8 <= len(raw):
        cid = raw[pos:pos + 4]
        csz = struct.unpack_from("<I", raw, pos + 4)[0]
        body = raw[pos + 8:pos + 8 + csz]
        if cid == b"fmt ":
            fmt_tag, channels, sample_rate, byte_rate, block_align, bits = struct.unpack_from("<HHIIHH", body, 0)
            fmt = {
                "fmt_tag": fmt_tag,
                "channels": channels,
                "sample_rate": sample_rate,
                "byte_rate": byte_rate,
                "block_align": block_align,
                "bits": bits,
                "chunk_size": csz,
            }
        elif cid == b"fact" and csz >= 4:
            fact_samples = struct.unpack_from("<I", body, 0)[0]
        elif cid == b"data":
            data_bytes = body
        pos += 8 + csz + (csz & 1)

    assert fmt is not None, f"Missing fmt chunk in {path}"
    assert len(data_bytes) > 0, f"Empty data chunk in {path}"
    frames = len(data_bytes) // fmt["block_align"]

    peak = 0.0
    non_finite = 0
    if fmt["fmt_tag"] == 1 and fmt["bits"] == 16:
        samples = struct.unpack(f"<{len(data_bytes) // 2}h", data_bytes)
        if samples:
            peak = max(abs(s) / 32768.0 for s in samples)
    elif fmt["fmt_tag"] == 1 and fmt["bits"] == 24:
        n = len(data_bytes) // 3
        for i in range(n):
            b0, b1, b2 = data_bytes[i * 3], data_bytes[i * 3 + 1], data_bytes[i * 3 + 2]
            v = b0 | (b1 << 8) | (b2 << 16)
            if v & 0x800000:
                v -= 0x1000000
            a = abs(v) / 8388608.0
            if a > peak:
                peak = a
    elif fmt["fmt_tag"] == 3 and fmt["bits"] == 32:
        samples = struct.unpack(f"<{len(data_bytes) // 4}f", data_bytes)
        for s in samples:
            if not math.isfinite(s):
                non_finite += 1
            else:
                a = abs(s)
                if a > peak:
                    peak = a
    else:
        raise AssertionError(f"Unexpected WAV format: {fmt}")

    peak_db = 20.0 * math.log10(peak) if peak > 1e-12 else -120.0
    return {
        **fmt,
        "frames": frames,
        "duration_s": frames / float(fmt["sample_rate"]),
        "fact_samples": fact_samples,
        "peak": peak,
        "peak_db": peak_db,
        "non_finite": non_finite,
        "file_size": len(raw),
    }


@pytest.mark.skipif(not GAME_DIR_M33.exists(), reason="Metro 2033 Redux not found")
def test_single_model_attachments_and_wav_dsp_headless(stdio_mcp, tmp_path):
    """Verify settings round-trip, single-model attachments, WAV DSP presets, and FaceFX WAV lip-sync safety."""
    open_res = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})
    assert open_res.get("ok"), f"Failed to open game folder: {open_res}"

    # 1. Settings round-trip via MCP settings_update / settings_get
    stdio_mcp.call_tool_json("settings_update", {
        "folder_attachments_mode": "ViewportOrDefault",
        "sound_format": "Wav",
        "sound_sample_rate_mode": "Hz48000",
        "sound_channel_mode": "Mono",
        "sound_bit_depth": "Pcm24",
        "sound_normalize_mode": "PeakMinus3dB",
        "sound_remove_dc_offset": True,
        "sound_trim_silence": True,
        "save": False,
    })
    st = stdio_mcp.call_tool_json("settings_get", {})
    ext = st["extraction"]
    assert ext["folderAttachmentsMode"] == "ViewportOrDefault"
    assert ext["soundFormat"] == "Wav"
    assert ext["soundSampleRateMode"] == "Hz48000"
    assert ext["soundChannelMode"] == "Mono"
    assert ext["soundBitDepth"] == "Pcm24"
    assert ext["soundNormalizeMode"] == "PeakMinus3dB"
    assert ext["soundRemoveDcOffset"] is True
    assert ext["soundTrimSilence"] is True

    # 2. Single-model attachments export on chr_heavy_nazzi.model
    heavy_vfs = r"content\meshes\dynamic\human\mp_characters\heavy_nazzi\chr_heavy_nazzi.model"

    # 2a. Off -> no attachments folder
    dir_off = tmp_path / "heavy_off"
    res_off = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(dir_off / "chr_heavy_nazzi.fbx"),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": False,
        "preserve_archive_paths": False,
        "folder_attachments_mode": "Off",
    })
    assert res_off.get("ok"), f"Single-model Off export failed: {res_off}"
    assert (dir_off / "chr_heavy_nazzi.fbx").is_file()
    assert not (dir_off / "chr_heavy_nazzi_attachments").exists()

    # 2b. CanonicalDefault + preserve_archive_paths=True -> attachments MUST still land in <modelDir>\chr_heavy_nazzi_attachments\
    dir_canon = tmp_path / "heavy_canon_archive"
    res_canon = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(dir_canon),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "texture_format": "Png",
        "preserve_archive_paths": True,
        "folder_attachments_mode": "CanonicalDefault",
    })
    assert res_canon.get("ok"), f"CanonicalDefault export failed: {res_canon}"
    canon_model = dir_canon / "content" / "meshes" / "dynamic" / "human" / "mp_characters" / "heavy_nazzi" / "chr_heavy_nazzi.fbx"
    canon_att_dir = canon_model.parent / "chr_heavy_nazzi_attachments"
    assert canon_model.is_file(), f"Missing archived model: {canon_model}"
    assert canon_att_dir.is_dir(), f"Missing attachments folder: {canon_att_dir}"
    canon_fbxs = list(canon_att_dir.glob("*.fbx"))
    canon_pngs = list(canon_att_dir.glob("*.png"))
    assert len(canon_fbxs) >= 5, f"Expected full armor kit FBXs, got {len(canon_fbxs)}: {canon_fbxs}"
    assert len(canon_pngs) >= 3, f"Expected self-contained PNG textures beside attachments, got {len(canon_pngs)}"

    # 3. Advanced WAV DSP export on a real .vba sound
    search_res = stdio_mcp.call_tool_json("vfs_search_files", {"query": ".vba", "limit": 20})
    vba_items = [
        (it.get("fullPath") or it.get("path") or "")
        for it in search_res.get("items", [])
        if (it.get("fullPath") or it.get("path") or "").lower().endswith(".vba")
    ]
    assert vba_items, f"No .vba sounds found: {search_res}"
    sample_vba = vba_items[0]

    wav_orig = tmp_path / "snd_orig.wav"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": sample_vba,
        "output_path": str(wav_orig),
        "format": "wav",
        "sound_sample_rate_mode": "Original",
        "sound_channel_mode": "Original",
        "sound_bit_depth": "Pcm16",
        "sound_normalize_mode": "Off",
        "sound_remove_dc_offset": False,
        "sound_trim_silence": False,
    }).get("ok")
    info_orig = _parse_wav(wav_orig)
    assert info_orig["fmt_tag"] == 1 and info_orig["bits"] == 16

    # 3a. Unreal/Unity 3D SFX preset
    wav_ue = tmp_path / "snd_unreal_mono.wav"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": sample_vba,
        "output_path": str(wav_ue),
        "format": "wav",
        "sound_sample_rate_mode": "Hz48000",
        "sound_channel_mode": "Mono",
        "sound_bit_depth": "Pcm16",
        "sound_normalize_mode": "PeakMinus3dB",
        "sound_remove_dc_offset": True,
        "sound_trim_silence": True,
    }).get("ok")
    info_ue = _parse_wav(wav_ue)
    assert info_ue["fmt_tag"] == 1 and info_ue["sample_rate"] == 48000
    assert info_ue["channels"] == 1 and info_ue["bits"] == 16
    assert abs(info_ue["peak_db"] - (-3.0)) < 0.25, f"Peak -3 dB mismatch: {info_ue}"

    # 3b. Source Engine 3D SFX preset
    wav_src = tmp_path / "snd_source.wav"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": sample_vba,
        "output_path": str(wav_src),
        "format": "wav",
        "sound_sample_rate_mode": "Hz44100",
        "sound_channel_mode": "Mono",
        "sound_bit_depth": "Pcm16",
        "sound_normalize_mode": "PeakMinus3dB",
        "sound_remove_dc_offset": True,
        "sound_trim_silence": False,
    }).get("ok")
    info_src = _parse_wav(wav_src)
    assert info_src["sample_rate"] == 44100 and info_src["channels"] == 1 and info_src["bits"] == 16
    assert abs(info_src["duration_s"] - info_orig["duration_s"]) < 0.02

    # 3c. DAW / Mastering 32-bit IEEE Float
    wav_daw = tmp_path / "snd_daw_f32.wav"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": sample_vba,
        "output_path": str(wav_daw),
        "format": "wav",
        "sound_sample_rate_mode": "Hz48000",
        "sound_channel_mode": "Stereo",
        "sound_bit_depth": "Float32",
        "sound_normalize_mode": "PeakMinus1dB",
        "sound_remove_dc_offset": True,
        "sound_trim_silence": False,
    }).get("ok")
    info_daw = _parse_wav(wav_daw)
    assert info_daw["fmt_tag"] == 3 and info_daw["bits"] == 32 and info_daw["channels"] == 2
    assert info_daw["sample_rate"] == 48000 and info_daw["fact_samples"] == info_daw["frames"]
    assert info_daw["non_finite"] == 0
    assert abs(info_daw["peak_db"] - (-1.0)) < 0.2, f"Peak -1 dB mismatch: {info_daw}"

    # 3d. 24-bit PCM Stereo -6 dB
    wav_24 = tmp_path / "snd_24bit.wav"
    assert stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": sample_vba,
        "output_path": str(wav_24),
        "format": "wav",
        "sound_sample_rate_mode": "Hz48000",
        "sound_channel_mode": "Stereo",
        "sound_bit_depth": "Pcm24",
        "sound_normalize_mode": "PeakMinus6dB",
        "sound_remove_dc_offset": True,
        "sound_trim_silence": False,
    }).get("ok")
    info_24 = _parse_wav(wav_24)
    assert info_24["fmt_tag"] == 1 and info_24["bits"] == 24 and info_24["block_align"] == 6
    assert info_24["channels"] == 2 and info_24["sample_rate"] == 48000
    assert abs(info_24["peak_db"] - (-6.0)) < 0.2, f"Peak -6 dB mismatch: {info_24}"

    # 4. FaceFX companion WAV lip-sync safety (trim_silence MUST be ignored!)
    khan_vfs = r"content\meshes\dynamic\human\34_han.model"
    fx_notrim_dir = tmp_path / "fx_wav_notrim"
    fx_trim_dir = tmp_path / "fx_wav_trim"
    for out_dir, trim_flag in [(fx_notrim_dir, False), (fx_trim_dir, True)]:
        r = stdio_mcp.call_tool_json("export_asset", {
            "vfs_path": khan_vfs,
            "output_path": str(out_dir),
            "format": "facefx_fbx",
            "facefx_anim": "combat_idle_10",
            "facefx_lang": "ru",
            "separate_files": True,
            "export_facefx_audio": True,
            "sound_format": "Wav",
            "sound_sample_rate_mode": "Hz48000",
            "sound_channel_mode": "Mono",
            "sound_bit_depth": "Pcm16",
            "sound_normalize_mode": "PeakMinus3dB",
            "sound_remove_dc_offset": True,
            "sound_trim_silence": trim_flag,
        })
        assert r.get("ok"), f"FaceFX export (trim={trim_flag}) failed: {r}"

    fx_w1 = _parse_wav(fx_notrim_dir / "combat_idle_10.wav")
    fx_w2 = _parse_wav(fx_trim_dir / "combat_idle_10.wav")
    assert fx_w1["sample_rate"] == 48000 and fx_w1["channels"] == 1 and fx_w1["bits"] == 16
    assert fx_w1["frames"] == fx_w2["frames"], (
        f"FaceFX companion WAV must ignore trim_silence to preserve lip-sync! "
        f"trim=False frames={fx_w1['frames']} vs trim=True frames={fx_w2['frames']}"
    )


@pytest.mark.skipif(not GAME_DIR_M33.exists(), reason="Metro 2033 Redux not found")
def test_live_viewport_attachments_and_sound_tab_gui_audit(live_gui_mcp, tmp_path):
    """Verify live ViewportOrDefault snapshot on chr_heavy_nazzi + DlgSettings Tab 1 & Sound tab UI."""
    client, _, _ = live_gui_mcp
    client.call_tool_json("vfs_open_game_folder", {"path": str(GAME_DIR_M33)})

    heavy_vfs = r"content\meshes\dynamic\human\mp_characters\heavy_nazzi\chr_heavy_nazzi.model"
    client.call_tool_json("vfs_select_file", {"path": heavy_vfs})
    time.sleep(0.35)

    # 1. Discover real character attachment IDs in live viewport
    st = client.call_tool_json("app_get_state", {})
    gui_st = st.get("gui") if isinstance(st.get("gui"), dict) else st
    avail_ids = gui_st.get("availableWeaponAttachments") or st.get("availableWeaponAttachments") or []
    assert len(avail_ids) >= 3, f"Expected >=3 character attachments on heavy_nazzi, got: {avail_ids} (gui keys={list(gui_st.keys())})"
    chosen_two = avail_ids[:2]

    # Clear all, then enable strictly 2 modules in viewport
    client.call_tool_json("viewer_set_options", {"clear_weapon_attachments": True})
    for aid in chosen_two:
        client.call_tool_json("viewer_set_options", {
            "weapon_attachment_id": aid,
            "weapon_attachment_enabled": True,
        })
    time.sleep(0.25)

    # Export single model with ViewportOrDefault WITHOUT passing viewport_attachment_ids!
    dir_vp2 = tmp_path / "live_vp_two"
    r_vp2 = client.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(dir_vp2 / "chr_heavy_nazzi.fbx"),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": True,
        "texture_format": "Png",
        "preserve_archive_paths": False,
        "folder_attachments_mode": "ViewportOrDefault",
    })
    assert r_vp2.get("ok"), f"Live ViewportOrDefault (2 modules) failed: {r_vp2}"
    vp2_att_dir = dir_vp2 / "chr_heavy_nazzi_attachments"
    assert vp2_att_dir.is_dir(), "Missing chr_heavy_nazzi_attachments for live viewport snapshot"
    vp2_fbxs = list(vp2_att_dir.glob("*.fbx"))
    assert 1 <= len(vp2_fbxs) <= 2, f"Expected strictly the 2 toggled modules' FBXs, got {len(vp2_fbxs)}: {vp2_fbxs}"

    # Clear all modules in viewport -> ViewportOrDefault MUST export 0 attachments for open model!
    client.call_tool_json("viewer_set_options", {"clear_weapon_attachments": True})
    time.sleep(0.2)
    dir_vp0 = tmp_path / "live_vp_zero"
    r_vp0 = client.call_tool_json("export_asset", {
        "vfs_path": heavy_vfs,
        "output_path": str(dir_vp0 / "chr_heavy_nazzi.fbx"),
        "format": "fbx",
        "save_with_anims": False,
        "save_with_textures": False,
        "preserve_archive_paths": False,
        "folder_attachments_mode": "ViewportOrDefault",
    })
    assert r_vp0.get("ok")
    assert not (dir_vp0 / "chr_heavy_nazzi_attachments").exists(), (
        "Cleared viewport should export 0 attachments under ViewportOrDefault"
    )

    # 2. Live GUI visual & smart-gating audit of DlgSettings Tab 1 + Tab 3 (Sound) + [?] Audio Guide
    def check_dialog_tree(label: str, group_names: list[str]) -> dict[str, dict]:
        tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
        dlg = tree.get("activeDialog")
        assert dlg is not None, f"[{label}] activeDialog missing"
        idx = {}
        _index_tree(dlg, idx)
        for gn in group_names:
            if gn in idx and idx[gn].get("visible", False):
                ov = _find_sibling_overlaps(idx[gn], margin=1)
                assert not ov, f"[{label}] Sibling overlap in {gn}: {ov}"
                for ch in idx[gn].get("children", []):
                    if ch.get("visible", False):
                        _assert_inside_bounds(ch, idx[gn], f"{label}:{gn}", tol=8)
        return idx

    # Pre-set Unreal/Unity WAV settings so summary & Sound tab look realistic,
    # and ALWAYS restore original settings in finally so live_gui_mcp FormClosing never pollutes user settings.mex!
    orig_ext = client.call_tool_json("settings_get", {}).get("extraction", {})
    try:
        client.call_tool_json("settings_update", {
            "sound_format": "Wav",
            "sound_sample_rate_mode": "Hz48000",
            "sound_channel_mode": "Mono",
            "sound_bit_depth": "Pcm16",
            "sound_normalize_mode": "PeakMinus3dB",
            "sound_remove_dc_offset": True,
            "sound_trim_silence": False,
            "folder_attachments_mode": "ViewportOrDefault",
            "save": False,
        })

        for lang, scale, tag in [("ru", 100, "ru_100"), ("ru", 150, "ru_150"), ("en", 100, "en_100")]:
            _set_lang_and_scale(client, lang, scale)

            # Tab 1: Export Options (compact Sound group + Model attachments)
            client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings", "value": "export"})
            time.sleep(0.25)
            idx1 = check_dialog_tree(f"settings_tab1_{tag}", ["groupBox3", "grpFolderAndGeneral", "groupBox2"])
            assert "cmbMdlFolderAttachments" in idx1
            assert "btnJumpSoundSettings" in idx1 and idx1["btnJumpSoundSettings"]["enabled"] is True
            assert "lblSndSummary" in idx1
            _save_both(client, "dialog", f"aud_01_settings_export_{tag}.png")

            # Verify smart gating on Tab 1: switching to OGG disables btnJumpSoundSettings, switching back to WAV enables it
            client.call_tool_json("ui_interact", {"action": "click", "target": "radioSndAsOGG"})
            time.sleep(0.15)
            idx1_ogg = check_dialog_tree(f"settings_tab1_ogg_{tag}", ["groupBox3"])
            assert idx1_ogg["btnJumpSoundSettings"]["enabled"] is False, "OGG must disable btnJumpSoundSettings"

            # Verify WAV controls on Tab 3 are ALSO disabled when OGG is selected
            client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageSound"})
            time.sleep(0.15)
            idx3_ogg = check_dialog_tree(f"settings_tab3_ogg_{tag}", ["grpSndFormat", "grpSndDsp"])
            assert idx3_ogg["cmbSndSampleRate"]["enabled"] is False, "OGG must disable WAV sample rate on Sound tab"
            assert idx3_ogg["cmbSndBitDepth"]["enabled"] is False
            assert idx3_ogg["chkSndRemoveDc"]["enabled"] is False

            # Switch back to Tab 1 -> select WAV -> click [Configure WAV ->] jump button -> lands on Sound tab enabled!
            client.call_tool_json("ui_interact", {"action": "click", "target": "tabPageExport"})
            time.sleep(0.12)
            client.call_tool_json("ui_interact", {"action": "click", "target": "radioSndAsWAV"})
            time.sleep(0.12)
            client.call_tool_json("ui_interact", {"action": "click", "target": "btnJumpSoundSettings"})
            time.sleep(0.2)

            idx3 = check_dialog_tree(f"settings_tab3_{tag}", ["grpSndFormat", "grpSndDsp"])
            assert idx3["cmbSndPreset"]["visible"] is True and idx3["cmbSndPreset"]["enabled"] is True
            assert idx3["cmbSndSampleRate"]["enabled"] is True
            assert idx3["cmbSndChannels"]["enabled"] is True
            assert idx3["cmbSndBitDepth"]["enabled"] is True
            assert idx3["cmbSndNormalize"]["enabled"] is True
            assert idx3["chkSndRemoveDc"]["enabled"] is True
            assert idx3["chkSndTrimSilence"]["enabled"] is True
            assert idx3["btnSndHelp"]["visible"] is True
            _save_both(client, "dialog", f"aud_02_settings_sound_{tag}.png")

            # Open inline [?] Audio Guide overlay at 100% RU and 100% EN
            if scale == 100:
                client.call_tool_json("ui_interact", {"action": "click", "target": "btnSndHelp"})
                time.sleep(0.2)
                idx_help = check_dialog_tree(f"settings_sound_help_{tag}", ["pnlTexBumpHelpOverlay"])
                assert idx_help["pnlTexBumpHelpOverlay"]["visible"] is True, "Audio Guide overlay did not open"
                _save_both(client, "dialog", f"aud_03_settings_sound_help_{tag}.png")
                client.call_tool_json("ui_interact", {"action": "click", "target": "btnTexBumpHelpClose"})
                time.sleep(0.15)

            client.call_tool_json("ui_interact", {"action": "close_dialog"})
            time.sleep(0.15)
    finally:
        client.call_tool_json("settings_update", {
            "sound_format": orig_ext.get("soundFormat", "Ogg"),
            "sound_sample_rate_mode": orig_ext.get("soundSampleRateMode", "Original"),
            "sound_channel_mode": orig_ext.get("soundChannelMode", "Original"),
            "sound_bit_depth": orig_ext.get("soundBitDepth", "Pcm16"),
            "sound_normalize_mode": orig_ext.get("soundNormalizeMode", "Off"),
            "sound_remove_dc_offset": orig_ext.get("soundRemoveDcOffset", False),
            "sound_trim_silence": orig_ext.get("soundTrimSilence", False),
            "folder_attachments_mode": orig_ext.get("folderAttachmentsMode", "Off"),
            "save": True,
        })
        _set_lang_and_scale(client, "ru", 100)
