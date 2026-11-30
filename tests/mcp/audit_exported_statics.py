#!/usr/bin/env python3
"""
Exhaustive 4-stage auditor for exported MetroEX static models (FBX/OBJ + PBR textures).

Stages:
  1. Disk-level structural audit (100% of files): FBX/OBJ/MTL/PNG/TGA/DDS headers,
     truncation/zero-byte checks, raw .mesh leakage, PBR map consistency, alpha channels.
  2. Optional VFS completeness & ground-truth cross-check (via MetroEX --mcp-stdio):
     checks every .model in VFS against disk, distinguishing expected collision/invisible
     skips from silently missing models, and distinguishing textures absent in VFS from
     true MetroEX broken links.
  3. 100% parallel headless Blender 5.3 native C++ audit (wm.fbx_import / wm.obj_import):
     geometry (NaN, bounds, scale, empty meshes, custom normals, degenerate tris, collision
     leak), UVs (uv0/uv1), Vertex AO (VAO), materials & Principled BSDF PBR wiring
     (Diffuse sRGB, Normal/Roughness/Specular Non-Color, Normal Map node, Metallic=0, Alpha).
  4. Stratified legacy Python FBX spec warning pass (import_scene.fbx, up to N FBX files):
     catches NoMappingInformation / LayerElement / Python traceback spec regressions.

Usage:
  python tests/mcp/audit_exported_statics.py --export-dir D:\\path\\to\\statics [--game-dir "D:\\Games\\Metro 2033 Redux"]
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_METROEX_EXE = REPO_ROOT / "_build" / "MetroEX.exe"
DEFAULT_BLENDER_EXE = Path(r"D:\Programms\Steam\steamapps\common\Blender\blender.exe")
DEFAULT_GAME_DIR = Path(os.environ.get("METROEX_TEST_GAME_DIR", r"D:\Games\Metro 2033 Redux"))

MODEL_EXTS = {".fbx", ".obj"}
TEXTURE_EXTS = {".png", ".tga", ".dds"}
RAW_LEAK_EXTS = {".mesh", ".model"}
PBR_SUFFIXES = ("_normal", "_roughness", "_specular", "_height", "_bump", "_det", "_alpha", "_cornea")

# ---------------------------------------------------------------------------
# Lightweight MCP stdio client (self-contained so CLI works standalone)
# ---------------------------------------------------------------------------
class _McpStdio:
    def __init__(self, exe: Path):
        self.proc = subprocess.Popen(
            [str(exe), "--mcp-stdio"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        self._rid = 0

    def _rpc(self, method: str, params: dict[str, Any] | None = None) -> dict[str, Any]:
        self._rid += 1
        msg: dict[str, Any] = {"jsonrpc": "2.0", "id": self._rid, "method": method}
        if params is not None:
            msg["params"] = params
        assert self.proc.stdin and self.proc.stdout
        self.proc.stdin.write(json.dumps(msg) + "\n")
        self.proc.stdin.flush()
        while True:
            line = self.proc.stdout.readline()
            if not line:
                err = self.proc.stderr.read() if self.proc.stderr else ""
                raise RuntimeError(f"MetroEX --mcp-stdio terminated unexpectedly: {err[:1000]}")
            s = line.strip()
            if not s.startswith("{"):
                continue
            obj = json.loads(s)
            if obj.get("id") == self._rid:
                return obj

    def init_and_open(self, game_dir: Path) -> None:
        self._rpc(
            "initialize",
            {
                "protocolVersion": "2024-11-05",
                "capabilities": {},
                "clientInfo": {"name": "statics_auditor", "version": "1.0"},
            },
        )
        res = self.call("vfs_open_game_folder", {"path": str(game_dir)})
        if not res.get("ok"):
            raise RuntimeError(f"vfs_open_game_folder failed for {game_dir}: {res}")

    def call(self, name: str, arguments: dict[str, Any]) -> dict[str, Any]:
        r = self._rpc("tools/call", {"name": name, "arguments": arguments})
        content = r.get("result", {}).get("content", [])
        if not content:
            return {"ok": False, "error": str(r)}
        return json.loads(content[0]["text"])

    def close(self) -> None:
        try:
            self.proc.terminate()
            self.proc.wait(timeout=5)
        except Exception:
            try:
                self.proc.kill()
            except Exception:
                pass


# ---------------------------------------------------------------------------
# Stage 1: Disk-level structural audit (fast, 100% of files)
# ---------------------------------------------------------------------------
def _validate_png(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size < 33:
        return {"ok": False, "error": f"PNG too small ({size} bytes)"}
    try:
        with path.open("rb") as f:
            sig = f.read(8)
            if sig != b"\x89PNG\r\n\x1a\n":
                return {"ok": False, "error": f"Invalid PNG magic: {sig!r}"}
            ihdr_len, ihdr_type = struct.unpack(">I4s", f.read(8))
            if ihdr_type != b"IHDR" or ihdr_len < 13:
                return {"ok": False, "error": f"Missing/invalid IHDR ({ihdr_type!r}, len={ihdr_len})"}
            w, h, bit_depth, color_type = struct.unpack(">IIBB", f.read(10))
            if w == 0 or h == 0 or w > 32768 or h > 32768:
                return {"ok": False, "error": f"Invalid PNG dimensions {w}x{h}"}
            # Verify IEND chunk near end of file (catches truncated writes!)
            tail_read = min(size, 64)
            f.seek(size - tail_read)
            tail = f.read(tail_read)
            if b"IEND" not in tail:
                return {"ok": False, "error": "Truncated PNG (missing IEND trailer)"}
    except Exception as ex:
        return {"ok": False, "error": f"PNG read error: {ex}"}

    ct_map = {0: "Gray", 2: "RGB", 3: "Indexed", 4: "GrayA", 6: "RGBA"}
    has_alpha_channel = color_type in (4, 6)
    min_alpha = 255
    if has_alpha_channel:
        try:
            from PIL import Image
            with Image.open(path) as im:
                if "A" in im.getbands():
                    ext = im.getchannel("A").getextrema()
                    if ext is not None:
                        min_alpha = int(ext[0])
        except Exception:
            min_alpha = -1
    return {
        "ok": True,
        "width": w,
        "height": h,
        "bit_depth": bit_depth,
        "color_type": ct_map.get(color_type, str(color_type)),
        "has_alpha": has_alpha_channel,
        "min_alpha": min_alpha,
        "size": size,
    }


def _validate_tga(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size < 18:
        return {"ok": False, "error": f"TGA too small ({size} bytes)"}
    try:
        with path.open("rb") as f:
            hdr = f.read(18)
        img_type = hdr[2]
        w, h, bpp = struct.unpack_from("<HHB", hdr, 12)
        if img_type not in (1, 2, 3, 9, 10, 11) or w == 0 or h == 0:
            return {"ok": False, "error": f"Invalid TGA header type={img_type} {w}x{h} bpp={bpp}"}
        if img_type in (1, 2, 3):
            expected = 18 + hdr[0] + w * h * (bpp // 8)
            if size < expected:
                return {"ok": False, "error": f"Truncated uncompressed TGA ({size} < {expected})"}
        return {"ok": True, "width": w, "height": h, "bpp": bpp, "has_alpha": bpp == 32, "min_alpha": -1, "size": size}
    except Exception as ex:
        return {"ok": False, "error": f"TGA read error: {ex}"}


def _validate_dds(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size < 128:
        return {"ok": False, "error": f"DDS too small ({size} bytes)"}
    try:
        with path.open("rb") as f:
            hdr = f.read(128)
        if hdr[:4] != b"DDS ":
            return {"ok": False, "error": f"Invalid DDS magic: {hdr[:4]!r}"}
        dw_size, _flags, h, w = struct.unpack_from("<IIII", hdr, 4)
        if dw_size != 124 or w == 0 or h == 0:
            return {"ok": False, "error": f"Invalid DDS header dwSize={dw_size} {w}x{h}"}
        return {"ok": True, "width": w, "height": h, "has_alpha": True, "min_alpha": -1, "size": size}
    except Exception as ex:
        return {"ok": False, "error": f"DDS read error: {ex}"}


def _validate_fbx_header(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size < 64:
        return {"ok": False, "error": f"FBX too small ({size} bytes)"}
    try:
        with path.open("rb") as f:
            hdr = f.read(32)
        if hdr.startswith(b"Kaydara FBX Binary  \x00"):
            ver = struct.unpack_from("<I", hdr, 23)[0]
            if ver < 6000 or ver > 9000:
                return {"ok": False, "error": f"Unexpected FBX binary version {ver}"}
            return {"ok": True, "kind": "binary", "version": ver, "size": size}
        if hdr.lstrip().startswith(b"; FBX"):
            return {"ok": True, "kind": "ascii", "version": 0, "size": size}
        return {"ok": False, "error": f"Invalid FBX header: {hdr[:23]!r}"}
    except Exception as ex:
        return {"ok": False, "error": f"FBX read error: {ex}"}


def _validate_obj_and_mtl(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size == 0:
        return {"ok": False, "error": "Zero-byte OBJ file"}
    v_cnt = 0
    f_cnt = 0
    mtllibs: list[str] = []
    try:
        with path.open("r", encoding="utf-8", errors="replace") as f:
            for line in f:
                s = line.strip()
                if s.startswith("v "):
                    v_cnt += 1
                elif s.startswith("f "):
                    f_cnt += 1
                elif s.lower().startswith("mtllib "):
                    mtllibs.append(s[7:].strip())
    except Exception as ex:
        return {"ok": False, "error": f"OBJ read error: {ex}"}
    if v_cnt == 0 or f_cnt == 0:
        return {"ok": False, "error": f"OBJ has no geometry (verts={v_cnt}, faces={f_cnt})"}
    missing_mtls = [m for m in mtllibs if not (path.parent / m).exists()]
    return {"ok": True, "verts": v_cnt, "faces": f_cnt, "mtllibs": mtllibs, "missing_mtls": missing_mtls, "size": size}


def _validate_mtl(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size == 0:
        return {"ok": False, "error": "Zero-byte MTL file"}
    missing_maps: list[str] = []
    ref_maps: list[str] = []
    try:
        with path.open("r", encoding="utf-8", errors="replace") as f:
            for line in f:
                s = line.strip()
                low = s.lower()
                if low.startswith(("map_kd ", "map_ks ", "map_bump ", "bump ", "map_d ", "map_ns ", "map_pr ", "norm ")):
                    toks = s.split()
                    tex_rel = toks[-1]
                    ref_maps.append(tex_rel)
                    if not (path.parent / tex_rel).exists():
                        missing_maps.append(tex_rel)
    except Exception as ex:
        return {"ok": False, "error": f"MTL read error: {ex}"}
    return {"ok": True, "ref_maps": ref_maps, "missing_maps": missing_maps, "size": size}


def run_stage1_disk_audit(export_dir: Path, report_dir: Path) -> tuple[dict[str, Any], list[dict[str, Any]], dict[str, dict[str, Any]]]:
    findings: list[dict[str, Any]] = []
    model_files: list[Path] = []
    texture_meta: dict[str, dict[str, Any]] = {}  # lower abspath -> meta
    ext_counts: Counter[str] = Counter()
    total_bytes = 0
    raw_leaks: list[str] = []
    pbr_stats = {"normal": 0, "roughness": 0, "specular": 0, "height": 0, "diffuse_rgb": 0, "diffuse_rgba": 0, "rgba_actually_transparent": 0}
    report_dir_resolved = report_dir.resolve()

    for root, dirs, files in os.walk(export_dir):
        root_p = Path(root)
        # Skip report output directory itself if nested inside export_dir
        try:
            if root_p.resolve() == report_dir_resolved or report_dir_resolved in root_p.resolve().parents:
                dirs[:] = []
                continue
        except Exception:
            pass
        for fn in files:
            p = root_p / fn
            rel = p.relative_to(export_dir).as_posix()
            ext = p.suffix.lower()
            ext_counts[ext] += 1
            try:
                sz = p.stat().st_size
            except OSError as ex:
                findings.append({"stage": "disk", "severity": "ERROR", "code": "UNREADABLE_FILE", "file": rel, "detail": str(ex)})
                continue
            total_bytes += sz

            if sz == 0:
                findings.append({"stage": "disk", "severity": "ERROR", "code": "ZERO_BYTE_FILE", "file": rel, "detail": "0-byte file on disk"})
                continue

            if ext in RAW_LEAK_EXTS:
                raw_leaks.append(rel)
                findings.append({
                    "stage": "disk", "severity": "ERROR", "code": "RAW_MESH_LEAKED", "file": rel,
                    "detail": f"Raw unconverted {ext} file leaked into converted static export"
                })
                continue

            if ext == ".fbx":
                chk = _validate_fbx_header(p)
                if not chk["ok"]:
                    findings.append({"stage": "disk", "severity": "ERROR", "code": "CORRUPT_FBX", "file": rel, "detail": chk["error"]})
                else:
                    model_files.append(p)
            elif ext == ".obj":
                chk = _validate_obj_and_mtl(p)
                if not chk["ok"]:
                    findings.append({"stage": "disk", "severity": "ERROR", "code": "CORRUPT_OBJ", "file": rel, "detail": chk["error"]})
                else:
                    if chk["missing_mtls"]:
                        findings.append({
                            "stage": "disk", "severity": "ERROR", "code": "MISSING_MTL_FILE", "file": rel,
                            "detail": f"OBJ references missing MTL: {chk['missing_mtls']}"
                        })
                    model_files.append(p)
            elif ext == ".mtl":
                chk = _validate_mtl(p)
                if not chk["ok"]:
                    findings.append({"stage": "disk", "severity": "ERROR", "code": "CORRUPT_MTL", "file": rel, "detail": chk["error"]})
                elif chk["missing_maps"]:
                    findings.append({
                        "stage": "disk", "severity": "WARN", "code": "MTL_MISSING_TEX", "file": rel,
                        "detail": f"MTL references missing texture(s): {chk['missing_maps'][:6]}"
                    })
            elif ext in TEXTURE_EXTS:
                if ext == ".png":
                    chk = _validate_png(p)
                elif ext == ".tga":
                    chk = _validate_tga(p)
                else:
                    chk = _validate_dds(p)
                if not chk["ok"]:
                    findings.append({"stage": "disk", "severity": "ERROR", "code": "CORRUPT_TEXTURE", "file": rel, "detail": chk["error"]})
                else:
                    texture_meta[str(p.resolve()).lower()] = chk
                    stem_l = p.stem.lower()
                    if stem_l.endswith("_normal"):
                        pbr_stats["normal"] += 1
                    elif stem_l.endswith("_roughness"):
                        pbr_stats["roughness"] += 1
                    elif stem_l.endswith("_specular"):
                        pbr_stats["specular"] += 1
                    elif stem_l.endswith("_height"):
                        pbr_stats["height"] += 1
                    elif not stem_l.endswith(("_bump", "_det", "_cornea")):
                        if chk.get("has_alpha"):
                            pbr_stats["diffuse_rgba"] += 1
                            if 0 <= chk.get("min_alpha", 255) < 250:
                                pbr_stats["rgba_actually_transparent"] += 1
                        else:
                            pbr_stats["diffuse_rgb"] += 1

    # Skip LOD sibling files from standalone model count if needed? No — audit LODs too, they are real FBX/OBJ!
    model_files.sort()
    summary = {
        "total_files": sum(ext_counts.values()),
        "total_size_mb": round(total_bytes / (1024 * 1024), 2),
        "ext_counts": dict(sorted(ext_counts.items())),
        "valid_models_count": len(model_files),
        "valid_textures_count": len(texture_meta),
        "raw_leaks_count": len(raw_leaks),
        "pbr_stats": pbr_stats,
        "model_paths": [str(p) for p in model_files],
    }
    return summary, findings, texture_meta


# ---------------------------------------------------------------------------
# Stage 2: VFS completeness & missing-texture ground-truth cross-check
# ---------------------------------------------------------------------------
def _infer_vfs_roots(export_dir: Path, model_paths: list[str]) -> list[str]:
    """Infer VFS folder prefix(es) from exported directory layout."""
    rels = [Path(p).relative_to(export_dir).as_posix().lower() for p in model_paths]
    # Case 1: preserveArchivePaths -> content/meshes/static/...
    if any(r.startswith("content/meshes/") for r in rels):
        # Find deepest common prefix under content/meshes/
        parts_list = [Path(r).parent.parts for r in rels if r.startswith("content/meshes/")]
        common = list(parts_list[0])
        for pts in parts_list[1:]:
            k = 0
            while k < len(common) and k < len(pts) and common[k] == pts[k]:
                k += 1
            common = common[:k]
        if len(common) >= 2:
            return ["\\".join(common)]
        return [r"content\meshes\static"]
    # Case 2: folder_convert on 'static' -> <export_dir>/static/... or <export_dir>/alley_props/...
    top_dirs = {Path(r).parts[0] for r in rels if len(Path(r).parts) > 1}
    if "static" in top_dirs:
        return [r"content\meshes\static"]
    return []


def run_stage2_vfs_check(
    export_dir: Path,
    model_paths: list[str],
    game_dir: Path | None,
    metroex_exe: Path,
    explicit_vfs_root: str | None,
) -> tuple[dict[str, Any], list[dict[str, Any]], _McpStdio | None]:
    if not game_dir or not (game_dir / "content.vfx").exists() or not metroex_exe.exists():
        return {"enabled": False, "reason": "game_dir or MetroEX.exe not provided/found"}, [], None

    findings: list[dict[str, Any]] = []
    mcp = _McpStdio(metroex_exe)
    mcp.init_and_open(game_dir)

    vfs_roots = [explicit_vfs_root] if explicit_vfs_root else _infer_vfs_roots(export_dir, model_paths)
    if not vfs_roots:
        return {
            "enabled": True,
            "vfs_completeness_checked": False,
            "reason": "Could not infer --vfs-root from flat export layout (VFS texture cross-check still active)",
        }, findings, mcp

    # Build fast set of exported model stems + relative paths (excluding _lod1/_lod2)
    exported_stems_by_dir: set[str] = set()
    exported_stems_any: set[str] = set()
    for mp in model_paths:
        rel = Path(mp).relative_to(export_dir)
        stem = rel.stem.lower()
        if stem.endswith(("_lod1", "_lod2", "_lod3")):
            continue
        exported_stems_any.add(stem)
        rel_no_ext = rel.with_suffix("").as_posix().lower()
        exported_stems_by_dir.add(rel_no_ext)

    vfs_models: list[str] = []
    for vr in vfs_roots:
        vr_norm = vr.replace("/", "\\").strip("\\")
        res = mcp.call("vfs_search_files", {"query": vr_norm + "\\", "limit": 10000})
        for it in res.get("items", []):
            fp = it.get("fullPath", "")
            if fp.lower().endswith(".model"):
                vfs_models.append(fp)

    missing_candidates: list[str] = []
    for vp in vfs_models:
        vp_posix = vp.replace("\\", "/").lower()
        no_ext = vp_posix[:-6]  # strip .model
        stem = Path(vp_posix).stem
        # Match either exact archive path, suffix path (e.g. static/... or cars/base/...), or stem
        matched = False
        if no_ext in exported_stems_by_dir:
            matched = True
        else:
            # Strip leading content/meshes/ or content/meshes/static/
            for pref in ("content/meshes/", "content/meshes/static/"):
                if no_ext.startswith(pref) and no_ext[len(pref):] in exported_stems_by_dir:
                    matched = True
                    break
            if not matched and len(vfs_roots) == 1:
                vr_p = vfs_roots[0].replace("\\", "/").strip("/").lower()
                if no_ext.startswith(vr_p + "/"):
                    tail = no_ext[len(vr_p) + 1:]
                    leaf_dir = Path(vr_p).name
                    if tail in exported_stems_by_dir or f"{leaf_dir}/{tail}" in exported_stems_by_dir:
                        matched = True
        if not matched:
            missing_candidates.append(vp)

    expected_skips = 0
    real_missing = 0
    for vp in missing_candidates:
        # Inspect in VFS to distinguish collision-only/broken-link archive models from true export drops
        insp = mcp.call("inspect_model", {"path": vp, "include_motions": False})
        if not insp.get("ok"):
            expected_skips += 1
            findings.append({
                "stage": "vfs", "severity": "WARN", "code": "VFS_MODEL_UNLOADABLE", "file": vp,
                "detail": f"Model failed to load from VFS: {insp.get('error', '')}"
            })
            continue
        meshes = insp.get("meshes", [])
        # Check if all meshes are collision/invisible or missing external links
        renderable = 0
        for m in meshes:
            sh = (m.get("shader") or "").lower()
            tex = (m.get("texture") or "").lower()
            if m.get("isCollision") or "collision" in sh or "invisible" in sh or "collision" in tex:
                continue
            if int(m.get("vertices", 0)) > 0:
                renderable += 1
        if renderable == 0:
            expected_skips += 1
            findings.append({
                "stage": "vfs", "severity": "INFO", "code": "EXPECTED_SKIP_NO_RENDER_MESH", "file": vp,
                "detail": f"Skipped cleanly (0 renderable non-collision/non-invisible meshes out of {len(meshes)})"
            })
        else:
            real_missing += 1
            findings.append({
                "stage": "vfs", "severity": "ERROR", "code": "MISSING_VFS_MODEL", "file": vp,
                "detail": f"Renderable static model ({renderable} mesh(es)) exists in VFS but missing from export folder"
            })

    summary = {
        "enabled": True,
        "vfs_completeness_checked": True,
        "vfs_roots": vfs_roots,
        "vfs_models_found": len(vfs_models),
        "exported_matched": len(vfs_models) - len(missing_candidates),
        "expected_skips": expected_skips,
        "real_missing": real_missing,
    }
    return summary, findings, mcp


# ---------------------------------------------------------------------------
# Stage 3: 100% Parallel Headless Blender 5.3 Native C++ Audit Worker
# ---------------------------------------------------------------------------
BLENDER_NATIVE_WORKER_SCRIPT = r'''
import bpy
import json
import math
import os
import re
import sys
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
manifest_path, out_path = argv[0], argv[1]
with open(manifest_path, "r", encoding="utf-8") as f:
    cfg = json.load(f)

export_dir = cfg["export_dir"]
model_paths = cfg["model_paths"]
exclude_collision_expected = cfg["exclude_collision_expected"]
tex_meta = cfg["tex_meta"]  # lower abspath -> {"has_alpha": bool, "min_alpha": int, ...}

assert hasattr(bpy.ops.wm, "fbx_import"), "Blender 4.5+/5.x native C++ wm.fbx_import is required"
assert hasattr(bpy.ops.wm, "obj_import"), "Blender native C++ wm.obj_import is required"

COLLISION_RE = re.compile(r'(^|[\\/_\-.])(collision|phys_col|col_mesh)($|[\\/_\-.])', re.IGNORECASE)
ALPHA_SHADER_TOKENS = (
    "__glass", "__blended", "__foliage", "__alpha", "__decal", "__eye_add",
    "__transparent", "__grate", "__net", "__wire", "__water", "__leaves",
    "__flora", "__web", "__chain", "__fence", "alphatest", "glass", "foliage"
)

def purge_scene():
    for col in (bpy.data.objects, bpy.data.meshes, bpy.data.armatures, bpy.data.materials,
                bpy.data.images, bpy.data.actions, bpy.data.cameras, bpy.data.lights, bpy.data.textures):
        for item in list(col):
            try:
                col.remove(item, do_unlink=True)
            except Exception:
                pass

results = []

for idx, mpath in enumerate(model_paths):
    if idx % 60 == 0:
        bpy.ops.wm.read_factory_settings(use_empty=True)
    else:
        purge_scene()

    rel = os.path.relpath(mpath, export_dir).replace("\\", "/")
    ext = os.path.splitext(mpath)[1].lower()
    rec = {
        "file": rel,
        "ext": ext,
        "ok": True,
        "findings": [],
        "meshes": 0,
        "verts": 0,
        "polys": 0,
        "materials": 0,
        "armatures": 0,
        "has_uv0": False,
        "has_uv1": False,
        "has_vao": False,
        "has_custom_normals": False,
        "size_m": [0.0, 0.0, 0.0],
        "referenced_textures": [],
        "missing_textures": [],
    }

    try:
        if ext == ".fbx":
            bpy.ops.wm.fbx_import(filepath=mpath)
        elif ext == ".obj":
            bpy.ops.wm.obj_import(filepath=mpath)
    except Exception as ex:
        rec["ok"] = False
        rec["findings"].append({"severity": "ERROR", "code": "BLENDER_IMPORT_CRASH", "detail": str(ex)})
        results.append(rec)
        continue

    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    rec["meshes"] = len(meshes)
    rec["armatures"] = len(armatures)

    if len(meshes) == 0:
        rec["ok"] = False
        rec["findings"].append({"severity": "ERROR", "code": "EMPTY_SCENE", "detail": "Imported 0 mesh objects in Blender"})
        results.append(rec)
        continue

    # Check object scales
    for obj in meshes + armatures:
        sx, sy, sz = obj.scale
        if not (math.isfinite(sx) and math.isfinite(sy) and math.isfinite(sz)):
            rec["findings"].append({"severity": "ERROR", "code": "NAN_SCALE", "detail": f"Object '{obj.name}' has non-finite scale"})
        elif abs(sx - 1.0) > 0.02 or abs(sy - 1.0) > 0.02 or abs(sz - 1.0) > 0.02:
            rec["findings"].append({
                "severity": "ERROR", "code": "NON_UNIT_SCALE",
                "detail": f"Object '{obj.name}' scale=({sx:.4f},{sy:.4f},{sz:.4f}) != (1,1,1)"
            })

    bmin = Vector((1e18, 1e18, 1e18))
    bmax = Vector((-1e18, -1e18, -1e18))
    total_verts = 0
    total_polys = 0
    nan_verts = 0
    zero_area_polys = 0
    nan_uvs = 0
    missing_uv0_meshes = []
    collision_leaks = []
    any_uv0 = False
    any_uv1 = False
    any_vao = False
    any_cnorm = False

    for obj in meshes:
        me = obj.data
        nv = len(me.vertices)
        np = len(me.polygons)
        total_verts += nv
        total_polys += np
        if nv == 0 or np == 0:
            rec["findings"].append({"severity": "ERROR", "code": "EMPTY_MESH", "detail": f"Mesh '{obj.name}' verts={nv} polys={np}"})
            continue

        if exclude_collision_expected:
            if COLLISION_RE.search(obj.name):
                collision_leaks.append(obj.name)
            for mat in me.materials:
                if mat and COLLISION_RE.search(mat.name):
                    collision_leaks.append(f"mat:{mat.name}")

        mw = obj.matrix_world
        for v in me.vertices:
            p = mw @ v.co
            if not (math.isfinite(p.x) and math.isfinite(p.y) and math.isfinite(p.z)):
                nan_verts += 1
                continue
            if p.x < bmin.x: bmin.x = p.x
            if p.y < bmin.y: bmin.y = p.y
            if p.z < bmin.z: bmin.z = p.z
            if p.x > bmax.x: bmax.x = p.x
            if p.y > bmax.y: bmax.y = p.y
            if p.z > bmax.z: bmax.z = p.z

        for poly in me.polygons:
            if poly.area < 1e-10:
                zero_area_polys += 1

        if me.has_custom_normals:
            any_cnorm = True

        uv_count = len(me.uv_layers)
        if uv_count >= 1:
            any_uv0 = True
            uv_data = me.uv_layers[0].data
            # Fast spot+full finite check on UV0
            for d in uv_data:
                u, v = d.uv[0], d.uv[1]
                if not (math.isfinite(u) and math.isfinite(v)):
                    nan_uvs += 1
                    break
        elif any(m is not None for m in me.materials):
            missing_uv0_meshes.append(obj.name)
        if uv_count >= 2:
            any_uv1 = True
        if len(me.color_attributes) > 0:
            any_vao = True

    rec["verts"] = total_verts
    rec["polys"] = total_polys
    rec["has_uv0"] = any_uv0
    rec["has_uv1"] = any_uv1
    rec["has_vao"] = any_vao
    rec["has_custom_normals"] = any_cnorm

    if collision_leaks:
        rec["findings"].append({
            "severity": "ERROR", "code": "COLLISION_LEAKED",
            "detail": f"Collision geometry/material present despite exclude_collision: {sorted(set(collision_leaks))[:5]}"
        })
    if nan_verts > 0:
        rec["findings"].append({"severity": "ERROR", "code": "NAN_VERTICES", "detail": f"{nan_verts} non-finite vertices"})
    if nan_uvs > 0:
        rec["findings"].append({"severity": "ERROR", "code": "NAN_UV", "detail": f"Non-finite UV coordinates in {nan_uvs} mesh(es)"})
    if missing_uv0_meshes:
        rec["findings"].append({"severity": "ERROR", "code": "MISSING_UV0", "detail": f"Missing UV0 on textured mesh(es): {missing_uv0_meshes[:4]}"})

    if bmax.x >= bmin.x:
        sz = bmax - bmin
        rec["size_m"] = [round(sz.x, 4), round(sz.y, 4), round(sz.z, 4)]
        max_dim = max(sz.x, sz.y, sz.z)
        if max_dim < 1e-6:
            rec["findings"].append({"severity": "ERROR", "code": "DEGENERATE_BOUNDS", "detail": f"Zero bounding box {rec['size_m']}"})
        elif max_dim < 0.001:
            rec["findings"].append({"severity": "WARN", "code": "TINY_BOUNDS", "detail": f"Sub-millimeter bounds {rec['size_m']} m"})
        elif max_dim > 400.0:
            rel_low = rel.lower()
            is_env_panorama = any(tok in rel_low for tok in (
                "backgound", "background", "kreml", "ostankino", "terrain",
                "sky", "panorama", "city", "horizon", "tower", "floor_l16_tresh"
            ))
            if is_env_panorama and max_dim <= 3000.0:
                rec["findings"].append({
                    "severity": "INFO", "code": "LARGE_ENVIRONMENT_BOUNDS",
                    "detail": f"Large environment/panorama/landmark mesh {rec['size_m']} m (legitimate world-scale asset)"
                })
            else:
                rec["findings"].append({"severity": "ERROR", "code": "EXPLODED_BOUNDS", "detail": f"Exploded bounds {rec['size_m']} m (>400m, likely scale bug)"})

    if total_polys > 0 and zero_area_polys > 0:
        ratio = zero_area_polys / total_polys
        if ratio > 0.05:
            rec["findings"].append({
                "severity": "WARN", "code": "DEGENERATE_TRIS",
                "detail": f"{zero_area_polys}/{total_polys} ({ratio*100:.1f}%) zero-area polygons (original 4A geometry or export glitch)"
            })
        else:
            rec["findings"].append({
                "severity": "INFO", "code": "MINOR_DEGENERATE_TRIS",
                "detail": f"{zero_area_polys}/{total_polys} ({ratio*100:.2f}%) sliver polygons"
            })

    # Materials & PBR node graph audit
    used_mats = []
    seen_mat_ids = set()
    for obj in meshes:
        if len(obj.data.materials) == 0:
            rec["findings"].append({"severity": "WARN", "code": "NO_MATERIAL", "detail": f"Mesh '{obj.name}' has no material slots"})
        for m in obj.data.materials:
            if m and id(m) not in seen_mat_ids:
                seen_mat_ids.add(id(m))
                used_mats.append(m)
    rec["materials"] = len(used_mats)

    ref_tex_set = set()
    miss_tex_set = set()

    for mat in used_mats:
        nt = mat.node_tree
        if not nt:
            continue
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf is None:
            continue

        # Metallic regression check (ReflectionFactor bug turned opaque non-metals metallic!)
        if "Metallic" in bsdf.inputs and not bsdf.inputs["Metallic"].is_linked:
            mval = float(bsdf.inputs["Metallic"].default_value)
            if mval > 0.01:
                rec["findings"].append({
                    "severity": "ERROR", "code": "METALLIC_BUG",
                    "detail": f"Material '{mat.name}' has Metallic={mval:.3f} without Metallic map"
                })

        # Trace image textures connected to Principled BSDF sockets
        tex_nodes = [n for n in nt.nodes if n.type == "TEX_IMAGE"]
        diffuse_abspaths = []

        for tn in tex_nodes:
            img = tn.image
            if not img or not img.filepath:
                continue
            absp = os.path.normpath(bpy.path.abspath(img.filepath))
            absp_low = absp.lower()
            ref_tex_set.add(absp_low)
            if not os.path.exists(absp):
                miss_tex_set.add(absp)
                continue
            if img.size[0] == 0 or img.size[1] == 0:
                rec["findings"].append({
                    "severity": "ERROR", "code": "UNREADABLE_IMAGE",
                    "detail": f"Material '{mat.name}' image '{os.path.basename(absp)}' loaded as 0x0"
                })
                continue

            cs = img.colorspace_settings.name
            base_l = os.path.splitext(os.path.basename(absp))[0].lower()

            # Inspect outgoing links
            out_targets = []
            for out_s in tn.outputs:
                for lk in out_s.links:
                    out_targets.append((out_s.name, lk.to_node.type, lk.to_socket.name))

            if base_l.endswith("_normal"):
                if cs != "Non-Color":
                    rec["findings"].append({
                        "severity": "ERROR", "code": "WRONG_COLORSPACE_NORMAL",
                        "detail": f"Material '{mat.name}' normal '{os.path.basename(absp)}' has colorspace='{cs}' (expected Non-Color)"
                    })
                if not any(t[1] == "NORMAL_MAP" for t in out_targets):
                    rec["findings"].append({
                        "severity": "ERROR", "code": "NORMAL_MAP_NOT_CONNECTED",
                        "detail": f"Material '{mat.name}' normal '{os.path.basename(absp)}' not routed through Normal Map node: {out_targets}"
                    })
            elif base_l.endswith("_roughness"):
                if cs != "Non-Color":
                    rec["findings"].append({
                        "severity": "ERROR", "code": "WRONG_COLORSPACE_ROUGHNESS",
                        "detail": f"Material '{mat.name}' roughness '{os.path.basename(absp)}' has colorspace='{cs}' (expected Non-Color)"
                    })
            elif base_l.endswith("_specular"):
                if cs != "Non-Color":
                    rec["findings"].append({
                        "severity": "ERROR", "code": "WRONG_COLORSPACE_SPECULAR",
                        "detail": f"Material '{mat.name}' specular '{os.path.basename(absp)}' has colorspace='{cs}' (expected Non-Color)"
                    })
            elif any(t[1] == "BSDF_PRINCIPLED" and t[2] == "Base Color" for t in out_targets):
                diffuse_abspaths.append(absp_low)
                if cs != "sRGB":
                    feeds_alpha = any(t[1] == "BSDF_PRINCIPLED" and t[2] == "Alpha" for t in out_targets)
                    if cs == "Non-Color" and feeds_alpha:
                        rec["findings"].append({
                            "severity": "INFO", "code": "SHARED_ALPHA_DIFFUSE_CS",
                            "detail": f"Material '{mat.name}' shared BaseColor+Alpha image '{os.path.basename(absp)}' marked Non-Color by Blender 5.x FBX importer"
                        })
                    else:
                        rec["findings"].append({
                            "severity": "ERROR", "code": "WRONG_COLORSPACE_DIFFUSE",
                            "detail": f"Material '{mat.name}' diffuse '{os.path.basename(absp)}' has colorspace='{cs}' (expected sRGB)"
                        })

        # Alpha / transparency wiring check
        if "Alpha" in bsdf.inputs:
            alpha_inp = bsdf.inputs["Alpha"]
            mat_l = mat.name.lower()
            expects_alpha_shader = any(tok in mat_l for tok in ALPHA_SHADER_TOKENS)
            has_real_rgba_diffuse = any(
                (tex_meta.get(dp, {}).get("has_alpha") and 0 <= tex_meta.get(dp, {}).get("min_alpha", 255) < 250)
                for dp in diffuse_abspaths
            )
            if expects_alpha_shader and has_real_rgba_diffuse and not alpha_inp.is_linked:
                rec["findings"].append({
                    "severity": "ERROR", "code": "MISSING_ALPHA_LINK",
                    "detail": f"Transparent material '{mat.name}' uses RGBA diffuse with transparency, but BSDF.Alpha is unlinked"
                })
            if not alpha_inp.is_linked and float(alpha_inp.default_value) < 0.01:
                rec["findings"].append({
                    "severity": "ERROR", "code": "OPAQUE_ALPHA_ZERO",
                    "detail": f"Material '{mat.name}' has unlinked Alpha={alpha_inp.default_value:.3f} (invisible!)"
                })

    rec["referenced_textures"] = sorted(ref_tex_set)
    rec["missing_textures"] = sorted(miss_tex_set)
    results.append(rec)

with open(out_path, "w", encoding="utf-8") as f:
    json.dump({"results": results}, f)
'''


# ---------------------------------------------------------------------------
# Stage 4: Stratified Legacy Python FBX Spec Warning Audit
# ---------------------------------------------------------------------------
BLENDER_LEGACY_SPEC_SCRIPT = r'''
import bpy
import io
import json
import os
import sys
from contextlib import redirect_stdout, redirect_stderr

argv = sys.argv[sys.argv.index("--") + 1:]
manifest_path, out_path = argv[0], argv[1]
with open(manifest_path, "r", encoding="utf-8") as f:
    cfg = json.load(f)

export_dir = cfg["export_dir"]
fbx_paths = cfg["fbx_paths"]

BAD_PATTERNS = (
    "NoMappingInformation",
    "LayerElementColor",
    "LayerElementUV",
    "Traceback (most recent call last)",
    "ERROR",
)

def purge_scene():
    for col in (bpy.data.objects, bpy.data.meshes, bpy.data.armatures, bpy.data.materials,
                bpy.data.images, bpy.data.actions, bpy.data.textures):
        for item in list(col):
            try:
                col.remove(item, do_unlink=True)
            except Exception:
                pass

results = []
for idx, fp in enumerate(fbx_paths):
    if idx % 30 == 0:
        bpy.ops.wm.read_factory_settings(use_empty=True)
    else:
        purge_scene()
    rel = os.path.relpath(fp, export_dir).replace("\\", "/")
    buf_out, buf_err = io.StringIO(), io.StringIO()
    err_msg = ""
    try:
        with redirect_stdout(buf_out), redirect_stderr(buf_err):
            bpy.ops.import_scene.fbx(filepath=fp)
    except Exception as ex:
        err_msg = str(ex)
    combined = (buf_out.getvalue() + "\n" + buf_err.getvalue()).splitlines()
    hits = [ln.strip() for ln in combined if any(pat in ln for pat in BAD_PATTERNS) and "DisplacementColor" not in ln]
    results.append({"file": rel, "exception": err_msg, "spec_warnings": hits[:10]})

with open(out_path, "w", encoding="utf-8") as f:
    json.dump({"results": results}, f)
'''


def _run_blender_native_shard(
    worker_id: int,
    blender_exe: Path,
    worker_py: Path,
    tmp_dir: Path,
    export_dir: Path,
    shard: list[str],
    exclude_collision_expected: bool,
    tex_meta: dict[str, dict[str, Any]],
) -> list[dict[str, Any]]:
    manifest = tmp_dir / f"shard_{worker_id}.json"
    out_json = tmp_dir / f"shard_{worker_id}_out.json"
    # Filter tex_meta to only directories touched by this shard to keep JSON compact
    shard_dirs = {str(Path(p).parent.resolve()).lower() for p in shard}
    sub_tex = {k: v for k, v in tex_meta.items() if str(Path(k).parent).lower() in shard_dirs}
    manifest.write_text(json.dumps({
        "export_dir": str(export_dir),
        "model_paths": shard,
        "exclude_collision_expected": exclude_collision_expected,
        "tex_meta": sub_tex,
    }), encoding="utf-8")
    proc = subprocess.run(
        [
            str(blender_exe), "--background", "--factory-startup", "--python-exit-code", "1",
            "--python", str(worker_py), "--", str(manifest), str(out_json),
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=max(300, len(shard) * 4),
    )
    if proc.returncode != 0 or not out_json.exists():
        raise RuntimeError(
            f"Blender native worker {worker_id} failed (rc={proc.returncode}):\n"
            f"STDOUT:\n{proc.stdout[-1500:]}\nSTDERR:\n{proc.stderr[-1500:]}"
        )
    return json.loads(out_json.read_text(encoding="utf-8"))["results"]


def run_stage3_blender_native(
    export_dir: Path,
    model_paths: list[str],
    blender_exe: Path,
    workers: int,
    exclude_collision_expected: bool,
    tex_meta: dict[str, dict[str, Any]],
    mcp: _McpStdio | None,
) -> tuple[dict[str, Any], list[dict[str, Any]], list[dict[str, Any]]]:
    if not model_paths:
        return {"audited_models": 0, "elapsed_sec": 0.0}, [], []

    t0 = time.perf_counter()
    # Balanced greedy sharding by file size so all Blender workers finish together
    num_workers = max(1, min(workers, len(model_paths)))
    sized = sorted(((Path(p).stat().st_size, p) for p in model_paths), reverse=True)
    shards: list[list[str]] = [[] for _ in range(num_workers)]
    loads = [0] * num_workers
    for sz, mp in sized:
        bi = min(range(num_workers), key=lambda i: loads[i])
        shards[bi].append(mp)
        loads[bi] += sz

    all_records: list[dict[str, Any]] = []
    with tempfile.TemporaryDirectory(prefix="metroex_static_audit_") as td:
        tmp_dir = Path(td)
        worker_py = tmp_dir / "blender_native_worker.py"
        worker_py.write_text(BLENDER_NATIVE_WORKER_SCRIPT, encoding="utf-8")

        with concurrent.futures.ThreadPoolExecutor(max_workers=num_workers) as ex:
            futs = [
                ex.submit(
                    _run_blender_native_shard, i, blender_exe, worker_py, tmp_dir,
                    export_dir, shards[i], exclude_collision_expected, tex_meta,
                )
                for i in range(num_workers)
            ]
            for fut in concurrent.futures.as_completed(futs):
                all_records.extend(fut.result())

    all_records.sort(key=lambda r: r["file"])
    elapsed = time.perf_counter() - t0

    # Classify missing textures across all models (VFS cross-check when available!)
    vfs_tex_cache: dict[str, bool] = {}

    def tex_exists_in_vfs(stem_low: str) -> bool | None:
        if mcp is None:
            return None
        # Strip PBR suffixes to check base source texture in VFS
        base = stem_low
        for suf in PBR_SUFFIXES:
            if base.endswith(suf):
                base = base[:-len(suf)]
                break
        if base in vfs_tex_cache:
            return vfs_tex_cache[base]
        res = mcp.call("vfs_search_files", {"query": "\\" + base + ".", "limit": 50})
        found = False
        for it in res.get("items", []):
            fp = it.get("fullPath", "").lower()
            if "\\textures\\" in fp:
                fname = fp.rsplit("\\", 1)[-1]
                stem0 = fname.split(".", 1)[0]
                if stem0 == base:
                    found = True
                    break
        vfs_tex_cache[base] = found
        return found

    findings: list[dict[str, Any]] = []
    referenced_tex_global: set[str] = set()
    total_verts = 0
    total_polys = 0
    total_meshes = 0
    uv0_cnt = uv1_cnt = vao_cnt = cnorm_cnt = arm_cnt = 0

    for rec in all_records:
        total_verts += rec["verts"]
        total_polys += rec["polys"]
        total_meshes += rec["meshes"]
        if rec["has_uv0"]: uv0_cnt += 1
        if rec["has_uv1"]: uv1_cnt += 1
        if rec["has_vao"]: vao_cnt += 1
        if rec["has_custom_normals"]: cnorm_cnt += 1
        if rec["armatures"] > 0: arm_cnt += 1
        referenced_tex_global.update(rec["referenced_textures"])

        for fnd in rec["findings"]:
            findings.append({
                "stage": "blender_native",
                "severity": fnd["severity"],
                "code": fnd["code"],
                "file": rec["file"],
                "detail": fnd["detail"],
            })

        for mtex in rec["missing_textures"]:
            stem_l = Path(mtex).stem.lower()
            in_vfs = tex_exists_in_vfs(stem_l)
            if in_vfs is False:
                findings.append({
                    "stage": "blender_native",
                    "severity": "WARN",
                    "code": "MISSING_TEX_ABSENT_IN_VFS",
                    "file": rec["file"],
                    "detail": f"Texture '{Path(mtex).name}' not found on disk and absent in game VFS (archive leftover/DLC)",
                })
            else:
                findings.append({
                    "stage": "blender_native",
                    "severity": "ERROR",
                    "code": "MISSING_TEX_ON_DISK",
                    "file": rec["file"],
                    "detail": f"Broken texture link '{Path(mtex).name}' (missing at {mtex}"
                              + (", EXISTS in game VFS!)" if in_vfs else ")"),
                })

    # Count orphan textures on disk (INFO — expected for *_height.png and det_*.png since FBX has no slot for them)
    orphan_non_aux = 0
    for tk in tex_meta:
        if tk not in referenced_tex_global:
            st = Path(tk).stem.lower()
            if not st.endswith(("_height", "_bump")) and not st.startswith("det_"):
                orphan_non_aux += 1

    summary = {
        "importer": "wm.fbx_import / wm.obj_import (Blender 5.x native C++)",
        "workers": num_workers,
        "audited_models": len(all_records),
        "elapsed_sec": round(elapsed, 2),
        "models_per_sec": round(len(all_records) / max(elapsed, 1e-3), 1),
        "total_meshes": total_meshes,
        "total_verts": total_verts,
        "total_polys": total_polys,
        "models_with_uv0": uv0_cnt,
        "models_with_uv1": uv1_cnt,
        "models_with_vao": vao_cnt,
        "models_with_custom_normals": cnorm_cnt,
        "models_with_armature": arm_cnt,
        "orphan_non_aux_textures": orphan_non_aux,
    }
    return summary, findings, all_records


def run_stage4_legacy_fbx_sample(
    export_dir: Path,
    model_paths: list[str],
    blender_records: list[dict[str, Any]],
    blender_exe: Path,
    sample_limit: int,
) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    fbx_all = [p for p in model_paths if Path(p).suffix.lower() == ".fbx"]
    if not fbx_all or sample_limit <= 0:
        return {"enabled": False, "sampled": 0}, []

    t0 = time.perf_counter()
    if len(fbx_all) <= sample_limit:
        selected = list(fbx_all)
    else:
        # Stratified selection: largest, smallest, VAO/UV1, suspect models, and evenly spaced across folders
        by_rel = {r["file"]: r for r in blender_records}
        picked: list[str] = []
        seen: set[str] = set()

        def add_one(p: str) -> None:
            if p not in seen and len(picked) < sample_limit:
                seen.add(p)
                picked.append(p)

        sized = sorted(fbx_all, key=lambda p: Path(p).stat().st_size, reverse=True)
        for p in sized[:15]:
            add_one(p)
        for p in sized[-10:]:
            add_one(p)
        # Models with findings or multiple materials
        for p in fbx_all:
            rel = Path(p).relative_to(export_dir).as_posix()
            rec = by_rel.get(rel)
            if rec and (rec["findings"] or rec["materials"] >= 4 or rec["has_uv1"]):
                add_one(p)
            if len(picked) >= int(sample_limit * 0.65):
                break
        # Fill remaining evenly across sorted list (covers every subfolder)
        rem = [p for p in fbx_all if p not in seen]
        need = sample_limit - len(picked)
        if rem and need > 0:
            step = max(1.0, len(rem) / need)
            for i in range(need):
                idx = min(len(rem) - 1, int(i * step))
                add_one(rem[idx])
        selected = picked

    with tempfile.TemporaryDirectory(prefix="metroex_legacy_fbx_") as td:
        tmp_dir = Path(td)
        worker_py = tmp_dir / "blender_legacy_spec.py"
        worker_py.write_text(BLENDER_LEGACY_SPEC_SCRIPT, encoding="utf-8")
        manifest = tmp_dir / "legacy_in.json"
        out_json = tmp_dir / "legacy_out.json"
        manifest.write_text(json.dumps({"export_dir": str(export_dir), "fbx_paths": selected}), encoding="utf-8")

        proc = subprocess.run(
            [
                str(blender_exe), "--background", "--factory-startup", "--python-exit-code", "1",
                "--python", str(worker_py), "--", str(manifest), str(out_json),
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=max(180, len(selected) * 4),
        )
        if proc.returncode != 0 or not out_json.exists():
            raise RuntimeError(
                f"Blender legacy spec check failed (rc={proc.returncode}):\n"
                f"STDOUT:\n{proc.stdout[-1500:]}\nSTDERR:\n{proc.stderr[-1500:]}"
            )
        legacy_res = json.loads(out_json.read_text(encoding="utf-8"))["results"]

    findings: list[dict[str, Any]] = []
    warn_files = 0
    for r in legacy_res:
        if r["exception"]:
            warn_files += 1
            findings.append({
                "stage": "blender_legacy_spec", "severity": "ERROR", "code": "LEGACY_FBX_CRASH",
                "file": r["file"], "detail": r["exception"],
            })
        elif r["spec_warnings"]:
            warn_files += 1
            findings.append({
                "stage": "blender_legacy_spec", "severity": "ERROR", "code": "LEGACY_FBX_SPEC_WARNING",
                "file": r["file"], "detail": " | ".join(r["spec_warnings"][:3]),
            })

    summary = {
        "enabled": True,
        "importer": "import_scene.fbx (Blender Python legacy spec audit)",
        "sampled": len(selected),
        "total_fbx": len(fbx_all),
        "files_with_warnings": warn_files,
        "elapsed_sec": round(time.perf_counter() - t0, 2),
    }
    return summary, findings


# ---------------------------------------------------------------------------
# Report generation (JSON + Russian Markdown)
# ---------------------------------------------------------------------------
def _write_markdown_report(report: dict[str, Any], md_path: Path) -> None:
    s1 = report["stage1_disk"]
    s2 = report["stage2_vfs"]
    s3 = report["stage3_blender_native"]
    s4 = report["stage4_legacy_spec"]
    counts = report["counts"]
    status = "PASS" if counts["ERROR"] == 0 else "FAIL"

    lines: list[str] = [
        f"# Аудит экспорта статических моделей MetroEX — **{status}**",
        "",
        f"- **Папка экспорта**: `{report['export_dir']}`",
        f"- **Игра (VFS-сверка)**: `{report['game_dir'] or 'отключена'}`",
        f"- **Общее время аудита**: `{report['total_elapsed_sec']} сек`",
        f"- **Итого**: **ERROR = {counts['ERROR']}** | **WARN = {counts['WARN']}** | **INFO = {counts['INFO']}**",
        "",
        "## 1. Дисковый аудит (100% файлов)",
        "",
        "| Метрика | Значение |",
        "|---|---|",
        f"| Всего файлов / объём | `{s1['total_files']}` / `{s1['total_size_mb']} МБ` |",
        f"| Валидных моделей (FBX/OBJ) | `{s1['valid_models_count']}` |",
        f"| Валидных текстур (PNG/TGA/DDS) | `{s1['valid_textures_count']}` |",
        f"| Утечка сырых `.mesh`/`.model` | `{s1['raw_leaks_count']}` |",
        f"| PBR-карты (normal / rough / spec / height) | `{s1['pbr_stats']['normal']}` / `{s1['pbr_stats']['roughness']}` / `{s1['pbr_stats']['specular']}` / `{s1['pbr_stats']['height']}` |",
        f"| Диффуз RGB / RGBA (с реальной альфой) | `{s1['pbr_stats']['diffuse_rgb']}` / `{s1['pbr_stats']['diffuse_rgba']}` (`{s1['pbr_stats']['rgba_actually_transparent']}`) |",
        "",
        "## 2. Сверка полноты с VFS игры",
        "",
    ]
    if s2.get("vfs_completeness_checked"):
        lines.extend([
            f"- Корни VFS: `{', '.join(s2['vfs_roots'])}`",
            f"- Моделей `.model` в VFS: **`{s2['vfs_models_found']}`** → выгружено: **`{s2['exported_matched']}`**, штатно пропущено (коллизия/невидимые): **`{s2['expected_skips']}`**, реально пропало: **`{s2['real_missing']}`**",
        ])
    else:
        lines.append(f"- Статус: `{s2.get('reason', 'выключено')}`")

    lines.extend([
        "",
        "## 3. Blender 5.3 Нативный C++ аудит (100% моделей)",
        "",
        "| Метрика | Значение |",
        "|---|---|",
        f"| Проверено моделей / воркеров / скорость | `{s3.get('audited_models', 0)}` / `{s3.get('workers', 0)}` / `{s3.get('models_per_sec', 0)} мод/с` (`{s3.get('elapsed_sec', 0)} с`) |",
        f"| Суммарно мешей / вершин / полигонов | `{s3.get('total_meshes', 0)}` / `{s3.get('total_verts', 0):,}` / `{s3.get('total_polys', 0):,}` |",
        f"| UV0 / UV1 / VAO / Custom Normals | `{s3.get('models_with_uv0', 0)}` / `{s3.get('models_with_uv1', 0)}` / `{s3.get('models_with_vao', 0)}` / `{s3.get('models_with_custom_normals', 0)}` |",
        f"| Статиков с 1-костным скелетом (Armature) | `{s3.get('models_with_armature', 0)}` |",
        "",
        "## 4. Проверка FBX-спецификации (Python `import_scene.fbx`)",
        "",
        f"- Проверена стратифицированная выборка: **`{s4.get('sampled', 0)}` из `{s4.get('total_fbx', 0)}` FBX** за `{s4.get('elapsed_sec', 0)} с` → файлов с предупреждениями: **`{s4.get('files_with_warnings', 0)}`**",
        "",
        "## Сводка находок по кодам",
        "",
    ])

    by_code = report["counts_by_code"]
    if not by_code:
        lines.append("Дефектов и предупреждений не обнаружено (0).")
    else:
        lines.extend(["| Уровень | Код | Кол-во |", "|---|---|---|"])
        for sev in ("ERROR", "WARN", "INFO"):
            for code, cnt in sorted(by_code.get(sev, {}).items(), key=lambda x: -x[1]):
                lines.append(f"| **{sev}** | `{code}` | `{cnt}` |")

    for sev, title, cap in [("ERROR", "Критические ошибки (FAIL)", 100), ("WARN", "Предупреждения (WARN)", 60)]:
        items = [f for f in report["findings"] if f["severity"] == sev]
        if items:
            lines.extend(["", f"## {title} (показано {min(len(items), cap)} из {len(items)})", ""])
            for it in items[:cap]:
                lines.append(f"- `[{it['code']}]` `{it['file']}` — {it['detail']}")

    md_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def audit_statics_directory(
    export_dir: Path,
    game_dir: Path | None = None,
    vfs_root: str | None = None,
    report_dir: Path | None = None,
    blender_exe: Path = DEFAULT_BLENDER_EXE,
    metroex_exe: Path = DEFAULT_METROEX_EXE,
    workers: int | None = None,
    legacy_sample: int = 100,
    exclude_collision_expected: bool = True,
) -> dict[str, Any]:
    t_total = time.perf_counter()
    export_dir = export_dir.resolve()
    if not export_dir.is_dir():
        raise FileNotFoundError(f"Export directory does not exist: {export_dir}")
    if report_dir is None:
        report_dir = export_dir / "_statics_audit_report"
    report_dir.mkdir(parents=True, exist_ok=True)
    if workers is None:
        workers = max(2, min(6, (os.cpu_count() or 4) // 2))

    # Stage 1: Disk
    s1_summary, s1_findings, tex_meta = run_stage1_disk_audit(export_dir, report_dir)
    model_paths = s1_summary.pop("model_paths")

    # Stage 2: Optional VFS cross-check
    mcp: _McpStdio | None = None
    try:
        s2_summary, s2_findings, mcp = run_stage2_vfs_check(
            export_dir, model_paths, game_dir, metroex_exe, vfs_root
        )
        # Stage 3: 100% Blender 5.3 native C++ audit
        s3_summary, s3_findings, blender_records = run_stage3_blender_native(
            export_dir, model_paths, blender_exe, workers, exclude_collision_expected, tex_meta, mcp
        )
    finally:
        if mcp is not None:
            mcp.close()

    # Stage 4: Legacy Python FBX spec warning pass
    s4_summary, s4_findings = run_stage4_legacy_fbx_sample(
        export_dir, model_paths, blender_records, blender_exe, legacy_sample
    )

    all_findings = s1_findings + s2_findings + s3_findings + s4_findings
    sev_counts = {"ERROR": 0, "WARN": 0, "INFO": 0}
    by_code: dict[str, dict[str, int]] = {"ERROR": defaultdict(int), "WARN": defaultdict(int), "INFO": defaultdict(int)}
    for fnd in all_findings:
        sv = fnd["severity"]
        sev_counts[sv] = sev_counts.get(sv, 0) + 1
        by_code[sv][fnd["code"]] += 1

    report = {
        "export_dir": str(export_dir),
        "game_dir": str(game_dir) if game_dir else None,
        "total_elapsed_sec": round(time.perf_counter() - t_total, 2),
        "counts": sev_counts,
        "counts_by_code": {k: dict(v) for k, v in by_code.items() if v},
        "stage1_disk": s1_summary,
        "stage2_vfs": s2_summary,
        "stage3_blender_native": s3_summary,
        "stage4_legacy_spec": s4_summary,
        "findings": all_findings,
    }

    json_path = report_dir / "statics_audit_report.json"
    md_path = report_dir / "statics_audit_report.md"
    json_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    _write_markdown_report(report, md_path)
    report["report_json"] = str(json_path)
    report["report_md"] = str(md_path)
    return report


def main() -> int:
    ap = argparse.ArgumentParser(description="Exhaustive 4-stage auditor for exported MetroEX static models")
    ap.add_argument("--export-dir", required=True, help="Root folder containing exported static FBX/OBJ & textures")
    ap.add_argument("--game-dir", default="", help="Optional Metro game folder (content.vfx) for VFS completeness & missing-texture cross-check")
    ap.add_argument("--vfs-root", default="", help="Optional explicit VFS prefix (e.g. content\\meshes\\static)")
    ap.add_argument("--report-dir", default="", help="Output folder for JSON + Markdown report (default: <export-dir>\\_statics_audit_report)")
    ap.add_argument("--blender", default=str(DEFAULT_BLENDER_EXE), help="Path to blender.exe")
    ap.add_argument("--metroex", default=str(DEFAULT_METROEX_EXE), help="Path to MetroEX.exe")
    ap.add_argument("--workers", type=int, default=0, help="Parallel Blender worker count (0 = auto)")
    ap.add_argument("--legacy-sample", type=int, default=100, help="Number of stratified FBX files to verify with Python import_scene.fbx")
    ap.add_argument("--allow-collision", action="store_true", help="Do not flag collision geometry as ERROR")
    ap.add_argument("--fail-on-warn", action="store_true", help="Return non-zero exit code on WARN as well as ERROR")
    args = ap.parse_args()

    game_dir = Path(args.game_dir) if args.game_dir else None
    report_dir = Path(args.report_dir) if args.report_dir else None
    rep = audit_statics_directory(
        export_dir=Path(args.export_dir),
        game_dir=game_dir,
        vfs_root=args.vfs_root or None,
        report_dir=report_dir,
        blender_exe=Path(args.blender),
        metroex_exe=Path(args.metroex),
        workers=(args.workers if args.workers > 0 else None),
        legacy_sample=args.legacy_sample,
        exclude_collision_expected=not args.allow_collision,
    )

    c = rep["counts"]
    print(
        f"STATICS AUDIT {'PASS' if c['ERROR'] == 0 else 'FAIL'}: "
        f"models={rep['stage3_blender_native'].get('audited_models', 0)} "
        f"textures={rep['stage1_disk']['valid_textures_count']} "
        f"ERROR={c['ERROR']} WARN={c['WARN']} INFO={c['INFO']} "
        f"({rep['total_elapsed_sec']}s)"
    )
    print(f"Report MD:   {rep['report_md']}")
    print(f"Report JSON: {rep['report_json']}")
    if c["ERROR"] > 0 or (args.fail_on_warn and c["WARN"] > 0):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
