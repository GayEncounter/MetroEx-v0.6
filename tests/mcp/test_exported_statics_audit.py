"""
Exhaustive static models export autotest (Disk + VFS + 100% Blender 5.3 native C++ + Legacy FBX spec).

Two modes:
  1. User export folder audit:
       $env:METROEX_STATICS_EXPORT_DIR = "D:\\path\\to\\exported_statics"
       $env:METROEX_TEST_GAME_DIR      = "D:\\Games\\Metro 2033 Redux"  # optional VFS completeness cross-check
       pytest -v tests/mcp/test_exported_statics_audit.py

  2. Built-in self-test (default when METROEX_STATICS_EXPORT_DIR is unset):
       Exports a diverse control pack of real Metro 2033 Redux static folders (cars\\base + trees:
       glass, alpha-tested foliage, collisions, LODs, multi-material, UV1/VAO, PBR maps),
       runs the full 4-stage auditor, AND verifies negative defect detection (corrupt FBX,
       leaked .mesh, broken texture link, zero-byte PNG).
"""
from __future__ import annotations

import os
import shutil
from pathlib import Path

import pytest

from audit_exported_statics import (
    DEFAULT_BLENDER_EXE,
    DEFAULT_GAME_DIR,
    DEFAULT_METROEX_EXE,
    audit_statics_directory,
)


@pytest.mark.skipif(not DEFAULT_BLENDER_EXE.exists(), reason="Blender 5.3 not found")
def test_exported_statics_audit(stdio_mcp, tmp_path: Path):
    user_export_env = os.environ.get("METROEX_STATICS_EXPORT_DIR", "").strip()
    game_dir = Path(os.environ.get("METROEX_TEST_GAME_DIR", str(DEFAULT_GAME_DIR)))
    game_dir_opt = game_dir if (game_dir / "content.vfx").exists() else None

    if user_export_env:
        export_dir = Path(user_export_env)
        assert export_dir.is_dir(), f"METROEX_STATICS_EXPORT_DIR does not exist: {export_dir}"
        vfs_root = os.environ.get("METROEX_STATICS_VFS_ROOT", "").strip() or None
        rep = audit_statics_directory(
            export_dir=export_dir,
            game_dir=game_dir_opt,
            vfs_root=vfs_root,
            blender_exe=DEFAULT_BLENDER_EXE,
            metroex_exe=DEFAULT_METROEX_EXE,
        )
        assert rep["stage1_disk"]["valid_models_count"] > 0, "No static models found in METROEX_STATICS_EXPORT_DIR"
        errors = [f for f in rep["findings"] if f["severity"] == "ERROR"]
        assert not errors, (
            f"Found {len(errors)} ERROR(s) in exported statics (see {rep['report_md']}):\n"
            + "\n".join(f"  [{e['code']}] {e['file']}: {e['detail']}" for e in errors[:20])
        )
        return

    # Self-test mode: export real diverse static folders from Metro 2033 Redux and run full 4-stage audit!
    if game_dir_opt is None:
        pytest.skip("Metro 2033 Redux folder not found for self-test")

    res_open = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(game_dir_opt)})
    assert res_open.get("ok"), f"Failed to open game folder: {res_open}"

    exp_root = tmp_path / "statics_selftest"
    exp_root.mkdir(parents=True, exist_ok=True)

    # Export two rich static folders with preserve_archive_paths=False (standard folder_convert) + one prop
    # cars\base (multi-material vehicles, glass, collisions, LODs, PBR) + trees (alpha foliage, wind meshes)
    for folder_vfs in (r"content\meshes\static\cars\base", r"content\meshes\static\trees"):
        r = stdio_mcp.call_tool_json("export_asset", {
            "vfs_path": folder_vfs,
            "output_path": str(exp_root),
            "format": "folder_convert",
            "model_format": "Fbx",
            "texture_format": "Png",
            "save_with_textures": True,
            "save_surface_set": True,
            "save_with_anims": False,
            "exclude_collision": True,
            "folder_skip_aux_mesh_files": True,
            "bump_export_mode": "NormalAndPbr",
            "normal_map_convention": "OpenGL",
            "model_scale_mode": "Meters",
            "model_export_uv1_vao": True,
        })
        assert r.get("ok"), f"Static folder export failed for {folder_vfs}: {r}"

    # Verify VFS completeness on cars\base directly via full 4-stage auditor!
    rep = audit_statics_directory(
        export_dir=exp_root / "base",
        game_dir=game_dir_opt,
        vfs_root=r"content\meshes\static\cars\base",
        report_dir=tmp_path / "report_cars",
        blender_exe=DEFAULT_BLENDER_EXE,
        metroex_exe=DEFAULT_METROEX_EXE,
        workers=2,
        legacy_sample=50,
    )
    assert rep["stage1_disk"]["valid_models_count"] >= 3
    assert rep["stage2_vfs"]["vfs_completeness_checked"] is True
    assert rep["stage2_vfs"]["real_missing"] == 0, f"Missing VFS models: {rep['findings']}"
    assert rep["stage3_blender_native"]["audited_models"] == rep["stage1_disk"]["valid_models_count"]
    assert rep["stage4_legacy_spec"]["files_with_warnings"] == 0, f"Legacy FBX warnings: {rep['findings']}"
    assert Path(rep["report_md"]).exists() and Path(rep["report_json"]).exists()
    errors_cars = [f for f in rep["findings"] if f["severity"] == "ERROR"]
    assert not errors_cars, (
        f"cars\\base static audit found ERRORs:\n"
        + "\n".join(f"  [{e['code']}] {e['file']}: {e['detail']}" for e in errors_cars[:15])
    )

    # Also audit trees folder (alpha-tested foliage, RGBA channels, Alpha BSDF links!)
    rep_trees = audit_statics_directory(
        export_dir=exp_root / "trees",
        game_dir=game_dir_opt,
        vfs_root=r"content\meshes\static\trees",
        report_dir=tmp_path / "report_trees",
        blender_exe=DEFAULT_BLENDER_EXE,
        metroex_exe=DEFAULT_METROEX_EXE,
        workers=2,
        legacy_sample=50,
    )
    assert rep_trees["stage1_disk"]["valid_models_count"] >= 5
    assert rep_trees["stage2_vfs"]["real_missing"] == 0
    assert rep_trees["stage4_legacy_spec"]["files_with_warnings"] == 0
    errors_trees = [f for f in rep_trees["findings"] if f["severity"] == "ERROR"]
    assert not errors_trees, (
        f"trees static audit found ERRORs:\n"
        + "\n".join(f"  [{e['code']}] {e['file']}: {e['detail']}" for e in errors_trees[:15])
    )


@pytest.mark.skipif(not DEFAULT_BLENDER_EXE.exists(), reason="Blender 5.3 not found")
def test_statics_auditor_catches_real_defects(stdio_mcp, tmp_path: Path):
    """Negative test: inject real export bugs and prove the auditor catches every single one as ERROR."""
    game_dir = Path(os.environ.get("METROEX_TEST_GAME_DIR", str(DEFAULT_GAME_DIR)))
    if not (game_dir / "content.vfx").exists():
        pytest.skip("Metro 2033 Redux folder not found")

    res_open = stdio_mcp.call_tool_json("vfs_open_game_folder", {"path": str(game_dir)})
    assert res_open.get("ok")

    sabotage_dir = tmp_path / "sabotaged_static"
    sabotage_dir.mkdir(parents=True, exist_ok=True)
    out_fbx = sabotage_dir / "car_bw_01.fbx"
    r = stdio_mcp.call_tool_json("export_asset", {
        "vfs_path": r"content\meshes\static\cars\base\car_bw_01.model",
        "output_path": str(out_fbx),
        "format": "fbx",
        "texture_format": "Png",
        "save_with_textures": True,
        "save_with_anims": False,
        "exclude_collision": True,
    })
    assert r.get("ok"), r

    # Inject 4 distinct real-world export defects:
    # 1. Corrupt/truncated FBX
    (sabotage_dir / "broken_prop.fbx").write_bytes(b"NOT_A_VALID_FBX_HEADER_0000" * 5)
    # 2. Leaked raw .mesh file
    (sabotage_dir / "leaked_subpart.mesh").write_bytes(b"\x00\x01\x02\x03" * 16)
    # 3. Zero-byte PNG texture
    (sabotage_dir / "empty_tex.png").write_bytes(b"")
    # 4. Delete one real exported diffuse PNG (excluding det_* detail maps) so Blender hits a broken texture link that EXISTS in VFS!
    diffuse_pngs = sorted(
        p for p in sabotage_dir.glob("*.png")
        if p.name != "empty_tex.png"
        and not p.stem.lower().startswith("det_")
        and not p.stem.lower().endswith(("_normal", "_roughness", "_specular", "_height", "_bump"))
    )
    assert diffuse_pngs, "Expected exported diffuse PNG"
    diffuse_pngs[0].unlink()

    rep = audit_statics_directory(
        export_dir=sabotage_dir,
        game_dir=game_dir,
        report_dir=tmp_path / "sabotage_report",
        blender_exe=DEFAULT_BLENDER_EXE,
        metroex_exe=DEFAULT_METROEX_EXE,
        workers=1,
        legacy_sample=10,
    )
    err_codes = {f["code"] for f in rep["findings"] if f["severity"] == "ERROR"}
    assert "CORRUPT_FBX" in err_codes, f"Failed to catch corrupt FBX: {err_codes}"
    assert "RAW_MESH_LEAKED" in err_codes, f"Failed to catch leaked .mesh: {err_codes}"
    assert "ZERO_BYTE_FILE" in err_codes, f"Failed to catch zero-byte PNG: {err_codes}"
    assert "MISSING_TEX_ON_DISK" in err_codes, f"Failed to catch broken VFS-present texture link: {err_codes}"
