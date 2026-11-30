#!/usr/bin/env python3
"""MetroEX Zero-LLM Algorithmic Animation Audit & Visual UAT CLI.

Pure Python 3 standard library (zero third-party dependencies, zero LLM calls).

Modes:
  --headless (default):
      Spawns `_build/MetroEX.exe --mcp-stdio`, opens the Metro game folder or VFX,
      runs `audit_model_animations` (or `analyze_animation` when `--motion` is set),
      writes `audit_report.json` (+ optional `--jsonl`), prints a concise summary
      table, and exits with code 0 if 0 CRITICAL anomalies else 2.

  --visual-uat:
      Connects to a running live MetroEX GUI HTTP MCP server (`--mcp-url`, default
      http://127.0.0.1:48080/mcp), runs the audit/analysis, and automatically
      captures paired PNG views (`bind_front_ortho`, `anim_front_ortho`,
      `anim_side_ortho_names`, `head_front_ortho`, `head_side_ortho`) into
      `--out-dir` for `--motion` or the top-N flagged clips.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple


class StdioMcpClient:
    """JSON-RPC 2.0 MCP client over stdio talking to `MetroEX.exe --mcp-stdio`."""

    def __init__(self, exe_path: Path):
        self.exe_path = exe_path
        self.proc = subprocess.Popen(
            [str(exe_path), "--mcp-stdio"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
            cwd=str(exe_path.parent),
        )
        self._next_id = 1

    def request(self, method: str, params: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        req_id = self._next_id
        self._next_id += 1
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            payload["params"] = params
        assert self.proc.stdin is not None and self.proc.stdout is not None
        self.proc.stdin.write(json.dumps(payload) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            stderr_text = self.proc.stderr.read() if self.proc.stderr else ""
            raise RuntimeError(f"MCP stdio closed unexpectedly on '{method}'. stderr={stderr_text}")
        resp = json.loads(line)
        if resp.get("id") != req_id:
            raise RuntimeError(f"MCP JSON-RPC id mismatch: expected {req_id}, got {resp.get('id')}")
        return resp

    def notify(self, method: str, params: Optional[Dict[str, Any]] = None) -> None:
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            payload["params"] = params
        assert self.proc.stdin is not None
        self.proc.stdin.write(json.dumps(payload) + "\n")
        self.proc.stdin.flush()

    def initialize(self) -> Dict[str, Any]:
        resp = self.request(
            "initialize",
            {
                "protocolVersion": "2025-03-26",
                "clientInfo": {"name": "anim_audit.py", "version": "1.0"},
            },
        )
        self.notify("notifications/initialized")
        return resp.get("result", {})

    def call_tool_json(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        resp = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        if "error" in resp:
            raise RuntimeError(f"JSON-RPC error calling {name}: {resp['error']}")
        result = resp["result"]
        content = result.get("content") or []
        text = content[0].get("text", "") if content else ""
        if result.get("isError", False):
            raise RuntimeError(f"MCP tool '{name}' returned error: {text}")
        return json.loads(text) if text else {}

    def close(self) -> None:
        try:
            if self.proc.stdin:
                self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=5)


class HttpMcpClient:
    """Streamable HTTP JSON-RPC 2.0 MCP client using pure Python stdlib urllib."""

    def __init__(self, mcp_url: str, timeout_s: float = 120.0):
        clean = mcp_url.rstrip("/")
        if clean.endswith("/mcp"):
            self.url = clean
            self.health_url = clean[:-4] + "/health"
        else:
            self.url = clean + "/mcp"
            self.health_url = clean + "/health"
        self.timeout_s = timeout_s
        self.session_id: Optional[str] = None
        self._next_id = 1

    def check_health(self) -> Dict[str, Any]:
        req = urllib.request.Request(self.health_url, method="GET")
        with urllib.request.urlopen(req, timeout=5.0) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def _post(self, payload: Dict[str, Any]) -> Tuple[int, Dict[str, str], str]:
        data = json.dumps(payload).encode("utf-8")
        headers = {"Content-Type": "application/json"}
        if self.session_id:
            headers["Mcp-Session-Id"] = self.session_id
        req = urllib.request.Request(self.url, data=data, headers=headers, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=self.timeout_s) as resp:
                resp_headers = {k.lower(): v for k, v in resp.headers.items()}
                body = resp.read().decode("utf-8", errors="replace")
                return resp.status, resp_headers, body
        except urllib.error.HTTPError as exc:
            body = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"HTTP {exc.code} calling {self.url}: {body}") from exc

    def request(self, method: str, params: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        req_id = self._next_id
        self._next_id += 1
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            payload["params"] = params
        status, headers, body = self._post(payload)
        if status != 200:
            raise RuntimeError(f"Unexpected HTTP status {status} for '{method}': {body}")
        if "mcp-session-id" in headers:
            self.session_id = headers["mcp-session-id"]
        return json.loads(body)

    def notify(self, method: str, params: Optional[Dict[str, Any]] = None) -> None:
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            payload["params"] = params
        self._post(payload)

    def initialize(self) -> Dict[str, Any]:
        resp = self.request(
            "initialize",
            {
                "protocolVersion": "2025-03-26",
                "clientInfo": {"name": "anim_audit.py-http", "version": "1.0"},
            },
        )
        self.notify("notifications/initialized")
        return resp.get("result", {})

    def call_tool_json(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        resp = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        if "error" in resp:
            raise RuntimeError(f"JSON-RPC error calling {name}: {resp['error']}")
        result = resp["result"]
        content = result.get("content") or []
        text = content[0].get("text", "") if content else ""
        if result.get("isError", False):
            raise RuntimeError(f"MCP tool '{name}' returned error: {text}")
        return json.loads(text) if text else {}

    def close(self) -> None:
        if not self.session_id:
            return
        try:
            req = urllib.request.Request(
                self.url,
                headers={"Mcp-Session-Id": self.session_id},
                method="DELETE",
            )
            urllib.request.urlopen(req, timeout=2.0).close()
        except Exception:
            pass


def sanitize_slug(text: str) -> str:
    slug = re.sub(r"[^A-Za-z0-9._-]+", "_", text.strip())
    return slug.strip("_") or "clip"


def default_exe_path() -> Path:
    repo_root = Path(__file__).resolve().parents[1]
    return repo_root / "_build" / "MetroEX.exe"


def build_motion_arg(motion_spec: str) -> Dict[str, Any]:
    s = motion_spec.strip()
    if s.isdigit():
        return {"motion_index": int(s)}
    return {"motion_name": s}


def print_single_report_table(report: Dict[str, Any]) -> None:
    summary = report.get("summary", {})
    print("=" * 84)
    print(f"MetroEX Animation Analysis: {report.get('motionName', '')} (idx={report.get('motionIndex')})")
    print("-" * 84)
    print(
        f"Model: {report.get('modelPath', '')}\n"
        f"Mode:  {report.get('partitionMode')} -> resolved='{report.get('resolvedPartitionName')}'  "
        f"Frames: {report.get('numFrames')} ({report.get('durationSeconds', 0.0):.3f}s @ {report.get('sampleFps', 30.0):.0f} fps)  "
        f"Elapsed: {report.get('elapsedMs', 0.0):.1f} ms"
    )
    print(
        f"Flags: 0x{int(report.get('flags', 0)):X}  delta={report.get('isDeltaMotion')}  "
        f"looped={report.get('isLoopedMotion')}  maskMismatch={report.get('hasAffectedMaskMismatch')}"
    )
    print(
        f"Peaks: maxRootStep={summary.get('maxRootStepM', 0.0):.4f}m  "
        f"maxBoneStep={summary.get('maxBoneStepM', 0.0):.4f}m  "
        f"faceMeanDelta={summary.get('faceMeanBindDeltaMm', 0.0):.2f}mm  "
        f"emptyFallbackBones={summary.get('emptyFallbackBones', 0)}"
    )
    print(
        f"Counts: CRITICAL={summary.get('criticalCount', 0)}  "
        f"WARN={summary.get('warnCount', 0)}  INFO={summary.get('infoCount', 0)}"
    )

    counts_by_code = report.get("anomalyCountsByCode") or {}
    if counts_by_code:
        print("-" * 84)
        print("Anomalies by Code:")
        for code, cnt in sorted(counts_by_code.items()):
            print(f"  {code:<26} {cnt}")

    anomalies = report.get("anomalies") or []
    if anomalies:
        print("-" * 84)
        print(f"{'SEV':<9} {'CODE':<22} {'BONE':<22} {'FRAME':>5} {'VALUE':>9}  DETAIL")
        print("-" * 84)
        for a in anomalies[:30]:
            print(
                f"{str(a.get('severity', '')):<9} "
                f"{str(a.get('code', '')):<22} "
                f"{str(a.get('boneName', ''))[:22]:<22} "
                f"{int(a.get('frame', 0)):>5} "
                f"{float(a.get('value', 0.0)):>9.4f}  "
                f"{str(a.get('detail', ''))}"
            )
    else:
        print("-" * 84)
        print("No anomalies detected.")
    print("=" * 84)


def print_batch_report_table(report: Dict[str, Any]) -> None:
    print("=" * 96)
    print(f"MetroEX Batch Animation Audit: {report.get('modelPath', '')}")
    print("-" * 96)
    print(
        f"Audited: {report.get('auditedMotions', 0)} / {report.get('totalMotions', 0)} "
        f"(matched={report.get('matchedMotions', 0)}, failed={report.get('failedLoadMotions', 0)})  "
        f"Mode: {report.get('partitionMode')}  Elapsed: {report.get('elapsedMs', 0.0):.1f} ms"
    )
    print(
        f"Motions: CRITICAL={report.get('criticalMotionsCount', 0)}  "
        f"WARN={report.get('warningMotionsCount', 0)}  "
        f"INFO={report.get('infoMotionsCount', 0)}  "
        f"CLEAN={report.get('cleanMotionsCount', 0)}"
    )

    counts_by_code = report.get("anomalyCountsByCode") or {}
    inst_by_code = report.get("anomalyInstancesByCode") or {}
    if counts_by_code:
        print("-" * 96)
        print(f"{'ANOMALY CODE':<28} {'MOTIONS':>10} {'INSTANCES':>12}")
        print("-" * 96)
        for code, cnt in sorted(counts_by_code.items(), key=lambda kv: (-kv[1], kv[0])):
            print(f"{code:<28} {cnt:>10} {inst_by_code.get(code, cnt):>12}")

    top = report.get("topAnomalousMotions") or []
    flagged = [m for m in top if m.get("criticalCount", 0) > 0 or m.get("warnCount", 0) > 0]
    display_rows = flagged if flagged else top[:10]
    if display_rows:
        print("-" * 96)
        header_label = "Top Flagged Motions:" if flagged else "Top Motions (none CRITICAL/WARN):"
        print(header_label)
        print(f"{'IDX':>5} {'SEV':<9} {'CRIT':>4} {'WARN':>4} {'ROOT_M':>7} {'BONE_M':>7} {'FACE_MM':>8}  {'NAME':<28} CODES")
        print("-" * 96)
        for m in display_rows:
            codes_str = ",".join(m.get("anomalyCodes") or [])
            print(
                f"{int(m.get('motionIndex', 0)):>5} "
                f"{str(m.get('maxSeverity', 'NONE')):<9} "
                f"{int(m.get('criticalCount', 0)):>4} "
                f"{int(m.get('warnCount', 0)):>4} "
                f"{float(m.get('maxRootStepM', 0.0)):>7.3f} "
                f"{float(m.get('maxBoneStepM', 0.0)):>7.3f} "
                f"{float(m.get('faceMeanBindDeltaMm', 0.0)):>8.2f}  "
                f"{str(m.get('motionName', ''))[:28]:<28} {codes_str}"
            )
    print("=" * 96)


def capture_visual_uat_for_clip(
    client: HttpMcpClient,
    out_dir: Path,
    motion_idx: int,
    motion_name: str,
    sample_time: float,
    partition_mode: str,
    eval_driven: bool,
    capture_target: str,
) -> Dict[str, Any]:
    clip_dir = out_dir / f"{motion_idx:04d}_{sanitize_slug(motion_name)}"
    clip_dir.mkdir(parents=True, exist_ok=True)
    captured: Dict[str, str] = {}

    def snap(label: str, viewer_opts: Dict[str, Any]) -> None:
        client.call_tool_json("viewer_set_options", viewer_opts)
        png_path = clip_dir / f"{label}.png"
        client.call_tool_json(
            "app_capture_screenshot",
            {
                "target": capture_target,
                "save_path": str(png_path),
                "include_base64": False,
            },
        )
        captured[label] = str(png_path)

    # 1. Bind Pose Front Ortho
    snap(
        "bind_front_ortho",
        {
            "play_anim": False,
            "motion_index": -1,
            "partition_mode": partition_mode,
            "eval_driven_bones": eval_driven,
            "projection": "ortho",
            "bones": False,
            "bone_names": False,
            "preset": "front",
            "focus": True,
        },
    )

    # 2. Animated Front Ortho
    snap(
        "anim_front_ortho",
        {
            "motion_index": motion_idx,
            "play_anim": False,
            "anim_time": sample_time,
            "partition_mode": partition_mode,
            "eval_driven_bones": eval_driven,
            "projection": "ortho",
            "bones": False,
            "bone_names": False,
            "preset": "front",
            "focus": True,
        },
    )

    # 3. Animated Side Ortho + 3D Bone Names
    snap(
        "anim_side_ortho_names",
        {
            "motion_index": motion_idx,
            "play_anim": False,
            "anim_time": sample_time,
            "projection": "ortho",
            "bones": True,
            "bone_names": True,
            "bone_sections": "all",
            "preset": "right",
            "focus": True,
        },
    )

    # 4. Head Focus Front Ortho
    snap(
        "head_front_ortho",
        {
            "motion_index": motion_idx,
            "play_anim": False,
            "anim_time": sample_time,
            "projection": "ortho",
            "bones": False,
            "bone_names": False,
            "preset": "front",
            "focus_bone": "bip01_head",
        },
    )

    # 5. Head Focus Side Ortho (Head + Face bones & labels)
    snap(
        "head_side_ortho",
        {
            "motion_index": motion_idx,
            "play_anim": False,
            "anim_time": sample_time,
            "projection": "ortho",
            "bones": True,
            "bone_names": True,
            "bone_sections": "head,face",
            "preset": "right",
            "focus_bone": "bip01_head",
        },
    )

    return {
        "motionIndex": motion_idx,
        "motionName": motion_name,
        "sampleTimeSec": sample_time,
        "captures": captured,
    }


def pick_sample_time_from_single(report: Dict[str, Any], override_time: Optional[float]) -> float:
    if override_time is not None:
        return max(0.0, override_time)
    for a in report.get("anomalies") or []:
        if a.get("severity") in ("CRITICAL", "WARN"):
            t = float(a.get("timeSec", 0.0))
            if t > 0.0:
                return t
    dur = float(report.get("durationSeconds", 0.0))
    return dur * 0.5 if dur > 0.0 else 0.0


def pick_sample_time_from_batch_entry(entry: Dict[str, Any], override_time: Optional[float]) -> float:
    if override_time is not None:
        return max(0.0, override_time)
    for a in entry.get("topAnomalies") or []:
        if a.get("severity") in ("CRITICAL", "WARN"):
            t = float(a.get("timeSec", 0.0))
            if t > 0.0:
                return t
    dur = float(entry.get("durationSeconds", 0.0))
    return dur * 0.5 if dur > 0.0 else 0.0


def build_arg_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        description="MetroEX Zero-LLM Deterministic Animation Audit & Visual UAT CLI"
    )
    p.add_argument("--game", help="Path to Metro game folder (containing content.vfx) or a single .vfx file.")
    p.add_argument("--model", help="VFS path to .model asset (e.g. content\\meshes\\dynamic\\human\\34_han_bandana.model).")
    p.add_argument("--motion", help="Optional motion name or zero-based index (runs single-clip analyze_animation).")
    p.add_argument("--mode", "--partition-mode", dest="mode", default="auto",
                   help="Partition mode: auto (default), raw, delta_face, or explicit partition name/index.")
    p.add_argument("--motion-filter", default="", help="Substring filter on motion name/path for batch audit.")
    p.add_argument("--bone-filter", default="", help="Optional bone name/index filter for single-clip analyze_animation.")
    p.add_argument("--offset", type=int, default=0, help="Batch audit offset (default 0).")
    p.add_argument("--limit", type=int, default=0, help="Batch audit limit (0 = all).")
    p.add_argument("--top-k", type=int, default=25, help="Top-K anomalous motions to return in batch audit (default 25).")
    p.add_argument("--only-anomalies", action="store_true", help="Only include CRITICAL/WARN motions in batch audit results/JSONL.")
    p.add_argument("--sample-fps", type=float, default=30.0, help="Sampling FPS (default 30).")
    p.add_argument("--root-teleport-m", type=float, default=0.18, help="Root single-step threshold in meters (default 0.18).")
    p.add_argument("--bone-teleport-m", type=float, default=0.25, help="Non-root bone step threshold in meters (default 0.25).")
    p.add_argument("--face-offset-warn-mm", type=float, default=5.0, help="Mean face bind delta warn threshold in mm (default 5.0).")
    p.add_argument("--stretch-ratio-warn", type=float, default=0.25, help="Segment length deviation warn ratio (default 0.25).")
    p.add_argument("--no-driven-bones", action="store_true", help="Disable procedural driven_bones evaluation.")
    p.add_argument("--lock-root", action="store_true", help="Lock root motion during single-clip analysis.")
    p.add_argument("--include-frames", action="store_true", help="Include per-frame array in single-clip report JSON.")
    p.add_argument("--out-dir", default="anim_audit_out", help="Output directory for audit_report.json and visual UAT PNGs.")
    p.add_argument("--report", default="", help="Optional explicit path for audit_report.json (default: <out-dir>/audit_report.json).")
    p.add_argument("--jsonl", default="", help="Optional path to stream per-frame or per-motion JSONL telemetry.")
    p.add_argument("--exe", default="", help="Path to MetroEX.exe (default: <repo>/_build/MetroEX.exe).")
    p.add_argument("--headless", action="store_true", help="Run via headless MetroEX.exe --mcp-stdio (default when --visual-uat is omitted).")
    p.add_argument("--visual-uat", action="store_true", help="Connect to live GUI HTTP MCP and capture paired UAT PNGs.")
    p.add_argument("--mcp-url", default="http://127.0.0.1:48080/mcp", help="Live GUI HTTP MCP endpoint URL.")
    p.add_argument("--visual-top", type=int, default=3, help="Number of top clips to capture in --visual-uat batch mode (default 3).")
    p.add_argument("--visual-time", type=float, default=None, help="Override animation timestamp (seconds) for visual UAT captures.")
    p.add_argument("--capture-target", default="viewport", choices=["viewport", "window"], help="Screenshot target for --visual-uat.")
    return p


def open_game_if_needed(client: Any, game_path: Optional[str], check_loaded: bool) -> None:
    if not game_path:
        return
    if check_loaded:
        state = client.call_tool_json("app_get_state")
        vfs = state.get("vfs") or {}
        if vfs.get("loaded") and os.path.normcase(str(vfs.get("sourcePath", ""))) == os.path.normcase(game_path):
            return
    if game_path.lower().endswith(".vfx"):
        res = client.call_tool_json("vfs_open_vfx", {"path": game_path})
    else:
        res = client.call_tool_json("vfs_open_game_folder", {"path": game_path})
    if not res.get("ok"):
        raise RuntimeError(f"Failed to open Metro game/VFX '{game_path}': {res}")


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    out_dir = Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report_path = Path(args.report).resolve() if args.report else (out_dir / "audit_report.json")
    report_path.parent.mkdir(parents=True, exist_ok=True)
    jsonl_path = str(Path(args.jsonl).resolve()) if args.jsonl else ""

    use_http = bool(args.visual_uat)
    client: Any = None
    t0 = time.perf_counter()

    try:
        if use_http:
            client = HttpMcpClient(args.mcp_url)
            client.check_health()
            client.initialize()
            open_game_if_needed(client, args.game, check_loaded=True)
            if args.model:
                sel = client.call_tool_json("vfs_select_file", {"path": args.model})
                if not sel.get("ok"):
                    raise RuntimeError(f"Failed to select model in GUI: {args.model}: {sel}")
        else:
            if not args.game:
                parser.error("--game is required in --headless mode")
            if not args.model:
                parser.error("--model is required in --headless mode")
            exe_path = Path(args.exe).resolve() if args.exe else default_exe_path()
            if not exe_path.exists():
                raise RuntimeError(f"MetroEX executable not found: {exe_path}")
            client = StdioMcpClient(exe_path)
            client.initialize()
            open_game_if_needed(client, args.game, check_loaded=False)

        eval_driven = not args.no_driven_bones

        if args.motion is not None:
            tool_args: Dict[str, Any] = {
                "partition_mode": args.mode,
                "eval_driven_bones": eval_driven,
                "lock_root": bool(args.lock_root),
                "sample_fps": args.sample_fps,
                "bone_filter": args.bone_filter,
                "include_frames": bool(args.include_frames),
                "root_teleport_m": args.root_teleport_m,
                "bone_teleport_m": args.bone_teleport_m,
                "face_offset_warn_mm": args.face_offset_warn_mm,
                "stretch_ratio_warn": args.stretch_ratio_warn,
            }
            if args.model:
                tool_args["path"] = args.model
            if jsonl_path:
                tool_args["jsonl_out_path"] = jsonl_path
            tool_args.update(build_motion_arg(args.motion))

            report = client.call_tool_json("analyze_animation", tool_args)
            if not report.get("ok"):
                raise RuntimeError(f"analyze_animation failed: {report.get('error', report)}")

            report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
            print_single_report_table(report)
            critical_count = int((report.get("summary") or {}).get("criticalCount", 0))

            if use_http:
                sample_t = pick_sample_time_from_single(report, args.visual_time)
                manifest = [
                    capture_visual_uat_for_clip(
                        client=client,
                        out_dir=out_dir,
                        motion_idx=int(report["motionIndex"]),
                        motion_name=str(report.get("motionName", "")),
                        sample_time=sample_t,
                        partition_mode=args.mode,
                        eval_driven=eval_driven,
                        capture_target=args.capture_target,
                    )
                ]
                manifest_path = out_dir / "visual_uat_manifest.json"
                manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
                print(f"Visual UAT captures saved to: {out_dir} (manifest: {manifest_path})")
        else:
            tool_args = {
                "partition_mode": args.mode,
                "eval_driven_bones": eval_driven,
                "motion_filter": args.motion_filter,
                "offset": args.offset,
                "limit": args.limit,
                "only_anomalies": bool(args.only_anomalies),
                "top_k": args.top_k,
                "sample_fps": args.sample_fps,
                "root_teleport_m": args.root_teleport_m,
                "bone_teleport_m": args.bone_teleport_m,
                "face_offset_warn_mm": args.face_offset_warn_mm,
                "stretch_ratio_warn": args.stretch_ratio_warn,
            }
            if args.model:
                tool_args["path"] = args.model
            if jsonl_path:
                tool_args["jsonl_out_path"] = jsonl_path

            report = client.call_tool_json("audit_model_animations", tool_args)
            if not report.get("ok"):
                raise RuntimeError(f"audit_model_animations failed: {report.get('error', report)}")

            report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
            print_batch_report_table(report)
            critical_count = int(report.get("criticalMotionsCount", 0))

            if use_http:
                top_list = report.get("topAnomalousMotions") or []
                targets = top_list[: max(0, args.visual_top)]
                manifest = []
                for entry in targets:
                    sample_t = pick_sample_time_from_batch_entry(entry, args.visual_time)
                    manifest.append(
                        capture_visual_uat_for_clip(
                            client=client,
                            out_dir=out_dir,
                            motion_idx=int(entry["motionIndex"]),
                            motion_name=str(entry.get("motionName", "")),
                            sample_time=sample_t,
                            partition_mode=args.mode,
                            eval_driven=eval_driven,
                            capture_target=args.capture_target,
                        )
                    )
                manifest_path = out_dir / "visual_uat_manifest.json"
                manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
                print(f"Visual UAT captures ({len(manifest)} clips) saved to: {out_dir}")

        wall_s = time.perf_counter() - t0
        print(f"Report written: {report_path} (wall={wall_s:.2f}s)")
        if jsonl_path:
            print(f"JSONL written:  {jsonl_path}")

        return 2 if critical_count > 0 else 0
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    finally:
        if client is not None:
            client.close()


if __name__ == "__main__":
    sys.exit(main())
