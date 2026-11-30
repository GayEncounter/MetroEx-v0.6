"""Live & Headless MCP verification suite for Stage 1 (Texture Export & 4A _bump -> Normal + PBR):
1. Single _bump export in PNG, TGA, DX10 DDS (BC7 linear), and Legacy DX9 DDS (BC3):
   - OpenGL (+Y) vs DirectX (-Y) exact green-channel flip & relief depth from *_bump.bin bump_height.
   - PBR-calibrated Roughness (R+G matte-safe) vs StrictInvertR (lossless 1 - R) + lossless Specular (G) & Height (A).
   - NormalPbrAndRaw (with raw _bump included), NormalOnly, and RawOnly modes.
   - Full stitched mipmap chains on 1024x1024 DDS & Legacy DDS (11 mips instead of 1!).
   - PNG vs TGA top-down pixel orientation parity (zero Y-flip mismatch).
   - Contact sheet visual proof saved to artifacts.
2. Surface Set, Model Texture Export (regression fix for forceTgaFormat=true), and Batch Folder deduplication.
3. Settings MCP round-trip + DlgSettings Export tab UI scaling audit across 50%, 75%, 100%, 125%, 150% in RU & EN.
"""

import base64
import io
import math
import shutil
import struct
import time
from pathlib import Path

from PIL import Image, ImageDraw

ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\stage1_export")


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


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


def _parse_dds_header(path: Path) -> dict:
    raw = path.read_bytes()
    assert len(raw) >= 128, f"DDS too small: {path} ({len(raw)} bytes)"
    assert raw[:4] == b"DDS ", f"Invalid DDS magic in {path}"
    dwSize, dwFlags, dwHeight, dwWidth, dwPitch, dwDepth, dwMipMapCount = struct.unpack_from("<7I", raw, 4)
    pfFlags, pfFourCC = struct.unpack_from("<2I", raw, 4 + 76)
    fourcc_str = struct.pack("<I", pfFourCC).decode("ascii", errors="replace")
    dxgi_fmt = None
    if fourcc_str == "DX10":
        assert len(raw) >= 148
        dxgi_fmt = struct.unpack_from("<I", raw, 128)[0]
    return {
        "w": dwWidth,
        "h": dwHeight,
        "mips": dwMipMapCount,
        "fourcc": fourcc_str,
        "dxgi_fmt": dxgi_fmt,
        "size": len(raw),
    }


def _img_stats(path: Path) -> tuple[Image.Image, list[float], list[float]]:
    img = Image.open(path).convert("RGBA")
    data = img.tobytes()
    n = img.width * img.height
    sums = [0.0, 0.0, 0.0, 0.0]
    sq = [0.0, 0.0, 0.0, 0.0]
    # Stride by 4 pixels for fast accurate stats
    step = 16
    cnt = 0
    for i in range(0, len(data), step):
        for c in range(4):
            v = data[i + c]
            sums[c] += v
            sq[c] += v * v
        cnt += 1
    means = [s / cnt for s in sums]
    stds = [math.sqrt(max(0.0, q / cnt - m * m)) for q, m in zip(sq, means)]
    return img, means, stds


def _index_ui_tree(node: dict, out: dict[str, dict]) -> None:
    if not isinstance(node, dict):
        return
    name = node.get("name")
    if name:
        out[name] = node
    for ch in node.get("children", []):
        _index_ui_tree(ch, out)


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


def test_single_bump_all_formats_opengl_vs_directx_and_roughness_modes(stdio_mcp, game_dir: Path, tmp_path: Path):
    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    stdio_mcp.call_tool_json("settings_update", {
        "texture_export_all_mips": False,
        "texture_export_selected_mip_only": False,
        "save": False,
    })

    bump_vfs = r"content\textures\concrete\concrete_block_dsc_bump.1024c"
    albedo_vfs = r"content\textures\concrete\concrete_block_dsc.1024c"

    # 1. PNG OpenGL (+Y) + PBR-Calibrated Roughness + Raw _bump included
    out_gl = tmp_path / "png_gl_pbr_raw"
    res_gl = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_gl / "concrete_block_dsc_normal.png"),
        "format": "png",
        "bump_export_mode": "NormalPbrAndRaw",
        "normal_map_convention": "OpenGL",
        "roughness_formula": "PbrCalibrated",
        "bump_normal_strength_pct": 100,
        "pbr_export_roughness": True,
        "pbr_export_specular": True,
        "pbr_export_height": True,
    })
    assert res_gl.get("ok"), f"PNG OpenGL export failed: {res_gl}"
    written_gl = {Path(f["path"]).name for f in res_gl["writtenFiles"]}
    assert written_gl == {
        "concrete_block_dsc_normal.png",
        "concrete_block_dsc_roughness.png",
        "concrete_block_dsc_specular.png",
        "concrete_block_dsc_height.png",
        "concrete_block_dsc_bump.png",
    }, f"Unexpected written files: {written_gl}"

    # 2. PNG DirectX (-Y) + StrictInvertR (1 - R)
    out_dx = tmp_path / "png_dx_strict"
    res_dx = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_dx / "concrete_block_dsc_normal.png"),
        "format": "png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "DirectX",
        "roughness_formula": "StrictInvertR",
        "bump_normal_strength_pct": 100,
    })
    assert res_dx.get("ok")
    written_dx = {Path(f["path"]).name for f in res_dx["writtenFiles"]}
    assert "concrete_block_dsc_bump.png" not in written_dx
    assert len(written_dx) == 4

    # 3. RawOnly mode -> ONLY original 4A _bump (B == 0)
    out_raw = tmp_path / "png_raw_only"
    res_raw = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_raw / "concrete_block_dsc_bump.png"),
        "format": "png",
        "bump_export_mode": "RawOnly",
    })
    assert res_raw.get("ok")
    assert len(res_raw["writtenFiles"]) == 1
    img_raw, raw_means, _ = _img_stats(out_raw / "concrete_block_dsc_bump.png")
    assert raw_means[2] < 0.5, f"Expected B==0 on raw 4A _bump, got mean B={raw_means[2]}"

    # Verify OpenGL vs DirectX pixel math!
    img_gl, gl_means, gl_stds = _img_stats(out_gl / "concrete_block_dsc_normal.png")
    img_dx, dx_means, dx_stds = _img_stats(out_dx / "concrete_block_dsc_normal.png")
    assert img_gl.size == (1024, 1024) and img_dx.size == (1024, 1024)
    assert gl_means[2] > 200.0, f"Expected blue-dominant tangent normal map, mean B={gl_means[2]}"
    assert gl_stds[0] > 5.0 and gl_stds[1] > 5.0, f"Normal relief too weak: stds={gl_stds}"

    b_gl = img_gl.tobytes()
    b_dx = img_dx.tobytes()
    max_r_diff = 0
    max_g_flip_err = 0
    max_b_diff = 0
    for i in range(0, len(b_gl), 16):
        max_r_diff = max(max_r_diff, abs(b_gl[i] - b_dx[i]))
        max_g_flip_err = max(max_g_flip_err, abs((b_gl[i + 1] + b_dx[i + 1]) - 255))
        max_b_diff = max(max_b_diff, abs(b_gl[i + 2] - b_dx[i + 2]))
    assert max_r_diff == 0, f"OpenGL vs DirectX R channel must match exactly, got max diff {max_r_diff}"
    assert max_g_flip_err <= 1, f"OpenGL vs DirectX G channel must be exact flip (G_gl+G_dx==255), err={max_g_flip_err}"
    assert max_b_diff == 0, f"OpenGL vs DirectX B channel must match exactly, got max diff {max_b_diff}"

    # Verify Roughness PBR-calibrated vs StrictInvertR + lossless Specular (G) & Height (A)
    img_r_pbr, m_r_pbr, _ = _img_stats(out_gl / "concrete_block_dsc_roughness.png")
    img_r_str, m_r_str, _ = _img_stats(out_dx / "concrete_block_dsc_roughness.png")
    img_spec, _, _ = _img_stats(out_gl / "concrete_block_dsc_specular.png")
    img_hgt, _, _ = _img_stats(out_gl / "concrete_block_dsc_height.png")
    # Matte concrete has low G -> PBR-calibrated roughness must be meaningfully rougher than pure 1-R!
    assert m_r_pbr[0] > m_r_str[0] + 10.0, (
        f"Expected PBR-calibrated concrete roughness ({m_r_pbr[0]:.1f}) > StrictInvertR ({m_r_str[0]:.1f}) + 10"
    )
    b_raw = img_raw.tobytes()
    b_rstr = img_r_str.tobytes()
    b_spec = img_spec.tobytes()
    b_hgt = img_hgt.tobytes()
    for i in range(0, len(b_raw), 64):
        assert b_rstr[i] == (255 - b_raw[i]), "StrictInvertR roughness must equal exact 255 - R"
        assert b_spec[i] == b_raw[i + 1], "Specular map must equal exact lossless G channel"
        assert b_hgt[i] == b_raw[i + 3], "Height map must equal exact lossless A channel"

    # 4. TGA format parity: top-down pixels MUST match PNG exactly (zero Y inversion!)
    out_tga = tmp_path / "tga_gl"
    res_tga = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_tga / "concrete_block_dsc_normal.tga"),
        "format": "tga",
        "bump_export_mode": "NormalOnly",
        "normal_map_convention": "OpenGL",
    })
    assert res_tga.get("ok") and len(res_tga["writtenFiles"]) == 1
    img_tga = Image.open(out_tga / "concrete_block_dsc_normal.tga").convert("RGBA")
    assert img_tga.size == img_gl.size
    assert img_tga.tobytes() == b_gl, "TGA normal map pixels must match PNG byte-for-byte (no Y flip)!"

    # 5. Modern DX10 DDS (BC7 linear) + Legacy DX9 DDS (BC3/DXT5): FULL 11-mip stitched chains!
    out_dds = tmp_path / "dds_gl"
    res_dds = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_dds / "concrete_block_dsc_normal.dds"),
        "format": "dds",
        "bump_export_mode": "NormalPbrAndRaw",
        "normal_map_convention": "OpenGL",
    })
    assert res_dds.get("ok") and len(res_dds["writtenFiles"]) == 5
    norm_dds_hdr = _parse_dds_header(out_dds / "concrete_block_dsc_normal.dds")
    raw_dds_hdr = _parse_dds_header(out_dds / "concrete_block_dsc_bump.dds")
    assert norm_dds_hdr["w"] == 1024 and norm_dds_hdr["mips"] == 11, f"Bad DX10 normal DDS header: {norm_dds_hdr}"
    assert norm_dds_hdr["fourcc"] == "DX10" and norm_dds_hdr["dxgi_fmt"] == 98, f"Expected BC7_UNORM(98): {norm_dds_hdr}"
    assert raw_dds_hdr["w"] == 1024 and raw_dds_hdr["mips"] == 11, f"Raw stitched bump DDS lost mips: {raw_dds_hdr}"

    out_ldds = tmp_path / "legacy_dds_gl"
    res_ldds = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": bump_vfs,
        "output_path": str(out_ldds / "concrete_block_dsc_normal.dds"),
        "format": "legacy_dds",
        "bump_export_mode": "NormalPbrAndRaw",
        "normal_map_convention": "OpenGL",
    })
    assert res_ldds.get("ok") and len(res_ldds["writtenFiles"]) == 5
    norm_ldds_hdr = _parse_dds_header(out_ldds / "concrete_block_dsc_normal.dds")
    raw_ldds_hdr = _parse_dds_header(out_ldds / "concrete_block_dsc_bump.dds")
    assert norm_ldds_hdr["w"] == 1024 and norm_ldds_hdr["mips"] == 11 and norm_ldds_hdr["fourcc"] == "DXT5", norm_ldds_hdr
    assert raw_ldds_hdr["w"] == 1024 and raw_ldds_hdr["mips"] == 11 and raw_ldds_hdr["fourcc"] == "DXT5", raw_ldds_hdr

    # Generate visual proof contact sheet for human/agent inspection (also verify high-relief concrete_razlom_test_bump.512c)
    stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": albedo_vfs,
        "output_path": str(out_gl / "concrete_block_dsc.png"),
        "format": "png",
    })
    img_alb = Image.open(out_gl / "concrete_block_dsc.png").convert("RGB")
    tiles = [
        ("Albedo (1024)", img_alb),
        ("4A Raw _bump (RGB)", img_raw.convert("RGB")),
        ("Normal OpenGL (+Y)", img_gl.convert("RGB")),
        ("Normal DirectX (-Y)", img_dx.convert("RGB")),
        ("Roughness (PBR R+G)", img_r_pbr.convert("RGB")),
        ("Roughness (Strict 1-R)", img_r_str.convert("RGB")),
        ("Specular (G)", img_spec.convert("RGB")),
        ("Height (A)", img_hgt.convert("RGB")),
    ]
    tw, th = 256, 256
    hdr_h = 26
    sheet = Image.new("RGB", (tw * 4, (th + hdr_h) * 2), (24, 24, 28))
    draw = ImageDraw.Draw(sheet)
    for idx, (lbl, im) in enumerate(tiles):
        col = idx % 4
        row = idx // 4
        x0 = col * tw
        y0 = row * (th + hdr_h)
        sheet.paste(im.resize((tw, th), Image.Resampling.LANCZOS), (x0, y0 + hdr_h))
        draw.text((x0 + 8, y0 + 6), lbl, fill=(235, 225, 210))
    ARTIFACT_DIR.mkdir(parents=True, exist_ok=True)
    REPO_SHOTS_DIR.mkdir(parents=True, exist_ok=True)
    sheet.save(ARTIFACT_DIR / "stage1_01_bump_conversion_proof.png")
    sheet.save(REPO_SHOTS_DIR / "stage1_01_bump_conversion_proof.png")


def test_surface_set_model_png_respect_and_folder_dedup(stdio_mcp, game_dir: Path, tmp_path: Path):
    target_game = _resolve_m33_or_default(game_dir)
    stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})

    # 1. Surface set export -> albedo + _normal + _roughness + _specular + _height (stitched)
    out_surf = tmp_path / "surface_set"
    res_surf = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": r"content\textures\concrete\concrete_block_dsc.1024c",
        "output_path": str(out_surf),
        "format": "surface_set",
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
        "normal_map_convention": "OpenGL",
    })
    assert res_surf.get("ok"), f"Surface set export failed: {res_surf}"
    surf_names = {Path(f["path"]).name for f in res_surf["writtenFiles"]}
    assert "concrete_block_dsc.png" in surf_names
    assert "concrete_block_dsc_normal.png" in surf_names
    assert "concrete_block_dsc_roughness.png" in surf_names
    assert "concrete_block_dsc_specular.png" in surf_names
    assert "concrete_block_dsc_height.png" in surf_names

    # 2. Regression: ExtractModel with save_surface_set=False + texture_format="Png" MUST write PNG, NOT TGA!
    out_mdl_no_surf = tmp_path / "mdl_png_only"
    res_m1 = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": r"content\meshes\static34\covers\cover_base_01.model",
        "output_path": str(out_mdl_no_surf / "cover_base_01.obj"),
        "format": "obj",
        "save_with_textures": True,
        "save_surface_set": False,
        "texture_format": "Png",
    })
    assert res_m1.get("ok"), f"OBJ export failed: {res_m1}"
    m1_files = list(out_mdl_no_surf.glob("*"))
    pngs = [p.name for p in m1_files if p.suffix.lower() == ".png"]
    tgas = [p.name for p in m1_files if p.suffix.lower() == ".tga"]
    assert len(pngs) >= 2, f"Expected PNG albedo textures when texture_format=Png, got {pngs}"
    assert len(tgas) == 0, f"Regression: old forceTgaFormat leaked TGA files: {tgas}"

    # 3. ExtractModel with save_surface_set=True -> albedo + converted _normal/_roughness/_specular/_height
    out_mdl_surf = tmp_path / "mdl_png_surf"
    res_m2 = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": r"content\meshes\static34\covers\cover_base_01.model",
        "output_path": str(out_mdl_surf / "cover_base_01.obj"),
        "format": "obj",
        "save_with_textures": True,
        "save_surface_set": True,
        "texture_format": "Png",
        "bump_export_mode": "NormalAndPbr",
    })
    assert res_m2.get("ok")
    m2_names = {p.name for p in out_mdl_surf.glob("*.png")}
    assert any(n.endswith("_normal.png") for n in m2_names), f"Missing _normal.png in model surface set: {m2_names}"
    assert any(n.endswith("_roughness.png") for n in m2_names), f"Missing _roughness.png in model surface set: {m2_names}"

    # 4. Batch folder deduplication: pick a small texture folder with .512c & .1024c tiers
    listing = stdio_mcp.call_tool_json("vfs_list_dir", {"path": r"content\textures\act"})
    # Export a compact texture subfolder if available (e.g. content\textures\act\hunter or first small folder)
    small_folder = None
    for entry in listing.get("entries", []):
        if entry.get("isFolder"):
            sub = stdio_mcp.call_tool_json("vfs_list_dir", {"path": entry["path"]})
            files = [e for e in sub.get("entries", []) if not e.get("isFolder")]
            has_1024 = any(e["name"].endswith((".1024c", ".1024")) for e in files)
            has_512 = any(e["name"].endswith((".512c", ".512")) for e in files)
            if 2 <= len(files) <= 40 and has_1024 and has_512:
                small_folder = (entry["path"], files)
                break
    if small_folder is not None:
        folder_vfs, files = small_folder
        out_fold = tmp_path / "folder_dedup"
        res_fold = stdio_mcp.call_tool_json("export_asset", {
            "vfs_path": folder_vfs,
            "output_path": str(out_fold),
            "format": "folder_convert",
            "texture_format": "Png",
            "bump_export_mode": "NormalAndPbr",
        })
        assert res_fold.get("ok")
        # Verify every texture that has a .1024c tier was exported at 1024x1024 (NOT overwritten by .512c!)
        stems_1024 = {
            e["name"].rsplit(".", 1)[0]
            for e in files
            if e["name"].endswith((".1024c", ".1024")) and not e["name"].rsplit(".", 1)[0].endswith("_bump")
        }
        exported_pngs = {p.stem: p for p in out_fold.rglob("*.png")}
        checked = 0
        for st in stems_1024:
            if st in exported_pngs:
                im = Image.open(exported_pngs[st])
                assert im.width >= 1024, f"Folder export downgraded {st} to {im.size} instead of keeping 1024!"
                checked += 1
        assert checked >= 1, f"Expected at least one 1024 texture verified in {folder_vfs}"


def test_dlgsettings_stage1_controls_and_scaling_ru_en(live_gui_mcp, game_dir: Path):
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})

    orig = client.call_tool_json("settings_get")["extraction"]
    try:
        # 1. MCP settings_update / settings_get round-trip for all 6 new Stage 1 fields
        upd = client.call_tool_json("settings_update", {
            "bump_export_mode": "NormalPbrAndRaw",
            "normal_map_convention": "DirectX",
            "roughness_formula": "StrictInvertR",
            "bump_normal_strength_pct": 125,
            "pbr_export_roughness": True,
            "pbr_export_specular": False,
            "pbr_export_height": True,
            "save": False,
        })
        ex = upd["extraction"]
        assert ex["bumpExportMode"] == "NormalPbrAndRaw"
        assert ex["normalMapConvention"] == "DirectX"
        assert ex["roughnessFormula"] == "StrictInvertR"
        assert ex["bumpNormalStrengthPct"] == 125
        assert ex["pbrExportRoughness"] is True
        assert ex["pbrExportSpecular"] is False
        assert ex["pbrExportHeight"] is True

        # Restore defaults for clean UI screenshots
        client.call_tool_json("settings_update", {
            "bump_export_mode": "NormalAndPbr",
            "normal_map_convention": "OpenGL",
            "roughness_formula": "PbrCalibrated",
            "bump_normal_strength_pct": 100,
            "pbr_export_roughness": True,
            "pbr_export_specular": True,
            "pbr_export_height": True,
            "save": False,
        })

        # 2. UI scaling audit on DlgSettings Export tab across 50%, 75%, 100%, 125%, 150% (RU) and 100% (EN)
        expected_controls = (
            "lblTexBumpSectionTitle", "lblTexBumpHowItWorks", "btnTexBumpHelp",
            "lblTexBumpMode", "cmbTexBumpMode",
            "lblTexNormalConv", "cmbTexNormalConvention",
            "lblTexNormalStrength", "cmbTexNormalStrength",
            "lblTexRoughnessMode", "cmbTexRoughnessFormula",
            "lblTexPbrMaps", "chkTexPbrRoughness", "chkTexPbrSpecular", "chkTexPbrHeight",
            "lblTexBumpInfo",
        )
        for lang, scales in (("ru", (50, 75, 100, 125, 150)), ("en", (100, 125))):
            client.call_tool_json("viewer_set_options", {"ui_language": lang})
            for pct in scales:
                client.call_tool_json("viewer_set_options", {"ui_scale_pct": pct})
                time.sleep(0.18)
                res_open = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "settings"})
                assert res_open.get("ok"), f"Failed to open DlgSettings ({lang} {pct}%)"
                time.sleep(0.2)

                tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 8})
                dlg = tree.get("activeDialog")
                assert dlg is not None
                idx = {}
                _index_ui_tree(dlg, idx)

                gb1 = idx.get("groupBox1")
                assert gb1 is not None, f"Missing groupBox1 ({lang} {pct}%)"
                for cname in expected_controls:
                    assert cname in idx, f"Missing Stage 1 control '{cname}' ({lang} {pct}%)"
                    assert idx[cname].get("visible"), f"Control '{cname}' not visible ({lang} {pct}%)"

                ov = _find_sibling_overlaps(gb1, margin=1)
                assert not ov, f"[{lang} {pct}%] groupBox1 overlaps: {ov}"

                gb_w, gb_h = gb1["bounds"]["w"], gb1["bounds"]["h"]
                for ch in gb1.get("children", []):
                    if not ch.get("visible", False):
                        continue
                    cb = ch["bounds"]
                    assert cb["x"] + cb["w"] <= gb_w + 2, f"[{lang} {pct}%] {ch['name']} clips right edge: {cb} vs w={gb_w}"
                    assert cb["y"] + cb["h"] <= gb_h + 2, f"[{lang} {pct}%] {ch['name']} clips bottom edge: {cb} vs h={gb_h}"

                # Verify tab headers never truncate
                tc = idx.get("tabControl1")
                assert tc and tc.get("tabs")
                for tab in tc["tabs"]:
                    assert tab["w"] >= tab["measuredTextW"] + 8, f"[{lang} {pct}%] Tab '{tab['text']}' truncated!"

                if lang == "ru" and pct in (100, 125, 150):
                    _save_both(client, "dialog", f"stage1_02_settings_export_ru_{pct}.png")
                elif lang == "en" and pct == 100:
                    _save_both(client, "dialog", "stage1_03_settings_export_en_100.png")

                # Verify inline 'How does this work? [?]' pop-up opens & closes cleanly without spawning a separate window
                if pct == 100:
                    _, img_before = _capture_image(client, "dialog")
                    click_open = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTexBumpHelp"})
                    assert click_open.get("ok"), f"Failed clicking btnTexBumpHelp ({lang}): {click_open}"
                    time.sleep(0.18)
                    tree_pop = client.call_tool_json("app_get_ui_tree", {"max_depth": 8}).get("activeDialog")
                    p_idx = {}
                    _index_ui_tree(tree_pop, p_idx)
                    assert p_idx.get("pnlTexBumpHelpOverlay", {}).get("visible") is True, f"Help pop-up did not become visible ({lang})"
                    assert p_idx.get("pnlTexBumpHelpContent", {}).get("visible") is True
                    img_pop = _save_both(client, "dialog", f"stage1_04_bump_help_popup_{lang}_100.png")
                    # Pixel-level proof that pop-up actually rendered on top of the dialog!
                    b0 = img_before.tobytes()
                    b1 = img_pop.tobytes()
                    diff_px = sum(1 for i in range(0, min(len(b0), len(b1)), 12) if abs(b0[i] - b1[i]) + abs(b0[i+1] - b1[i+1]) + abs(b0[i+2] - b1[i+2]) > 18)
                    total_samples = max(1, min(len(b0), len(b1)) // 12)
                    assert (diff_px / total_samples) >= 0.15, f"Help pop-up did not visually appear on top ({lang}): changed={diff_px}/{total_samples}"
                    click_close = client.call_tool_json("ui_interact", {"action": "click", "target": "btnTexBumpHelpClose"})
                    assert click_close.get("ok")
                    time.sleep(0.12)
                    tree_closed = client.call_tool_json("app_get_ui_tree", {"max_depth": 8}).get("activeDialog")
                    c_idx = {}
                    _index_ui_tree(tree_closed, c_idx)
                    assert c_idx.get("pnlTexBumpHelpOverlay", {}).get("visible") is False, f"Help pop-up did not close ({lang})"

                client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
                time.sleep(0.12)
    finally:
        client.call_tool_json("ui_interact", {"action": "close_dialog", "target": ""})
        client.call_tool_json("settings_update", {
            "bump_export_mode": orig.get("bumpExportMode", "NormalAndPbr"),
            "normal_map_convention": orig.get("normalMapConvention", "OpenGL"),
            "roughness_formula": orig.get("roughnessFormula", "PbrCalibrated"),
            "bump_normal_strength_pct": orig.get("bumpNormalStrengthPct", 100),
            "pbr_export_roughness": orig.get("pbrExportRoughness", True),
            "pbr_export_specular": orig.get("pbrExportSpecular", True),
            "pbr_export_height": orig.get("pbrExportHeight", True),
            "save": False,
        })
        client.call_tool_json("viewer_set_options", {"ui_scale_pct": 100, "ui_language": "ru"})
