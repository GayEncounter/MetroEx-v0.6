import json
import os
import socket
import subprocess
import time
from pathlib import Path
from typing import Any, Dict, Optional

import pytest
import requests

ROOT_DIR = Path(__file__).resolve().parents[2]
METROEX_EXE = ROOT_DIR / "_build" / "MetroEX.exe"
DEFAULT_GAME_DIR = Path(os.environ.get("METROEX_TEST_GAME_DIR", r"D:\GOG Games\Metro Last Light Redux"))
ARTIFACTS_DIR = ROOT_DIR / "tests" / "_artifacts"


def find_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class StdioMcpClient:
    """JSON-RPC 2.0 MCP client talking to MetroEX.exe --mcp-stdio."""

    def __init__(self, exe_path: Path, extra_args=None):
        cmd = [str(exe_path), "--mcp-stdio"] + (extra_args or [])
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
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
            stderr = self.proc.stderr.read() if self.proc.stderr else ""
            raise RuntimeError(f"MCP stdio closed unexpectedly on {method}. stderr={stderr}")
        resp = json.loads(line)
        assert resp.get("id") == req_id, f"ID mismatch: {resp}"
        return resp

    def notify(self, method: str, params: Optional[Dict[str, Any]] = None) -> None:
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            payload["params"] = params
        assert self.proc.stdin is not None
        self.proc.stdin.write(json.dumps(payload) + "\n")
        self.proc.stdin.flush()

    def initialize(self) -> Dict[str, Any]:
        resp = self.request("initialize", {"protocolVersion": "2025-03-26", "clientInfo": {"name": "pytest", "version": "1.0"}})
        self.notify("notifications/initialized")
        return resp["result"]

    def call_tool(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        resp = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        assert "error" not in resp, f"JSON-RPC error calling {name}: {resp}"
        return resp["result"]

    def call_tool_json(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        res = self.call_tool(name, arguments)
        assert not res.get("isError", False), f"Tool {name} returned isError=True: {res}"
        return json.loads(res["content"][0]["text"])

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
    """Streamable HTTP MCP client talking to live GUI MetroEX.exe."""

    def __init__(self, base_url: str):
        self.url = f"{base_url.rstrip('/')}/mcp"
        self.health_url = f"{base_url.rstrip('/')}/health"
        self.session_id: Optional[str] = None
        self._next_id = 1

    def wait_ready(self, timeout_s: float = 15.0) -> None:
        deadline = time.time() + timeout_s
        last_err = None
        while time.time() < deadline:
            try:
                r = requests.get(self.health_url, timeout=1.0)
                if r.status_code == 200:
                    return
            except Exception as exc:
                last_err = exc
            time.sleep(0.25)
        raise RuntimeError(f"MCP HTTP server did not become ready at {self.health_url}: {last_err}")

    def request(self, method: str, params: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        req_id = self._next_id
        self._next_id += 1
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            payload["params"] = params
        headers = {"Content-Type": "application/json"}
        if self.session_id:
            headers["Mcp-Session-Id"] = self.session_id
        r = requests.post(self.url, json=payload, headers=headers, timeout=60)
        assert r.status_code == 200, f"HTTP {r.status_code}: {r.text}"
        if "Mcp-Session-Id" in r.headers:
            self.session_id = r.headers["Mcp-Session-Id"]
        return r.json()

    def notify(self, method: str, params: Optional[Dict[str, Any]] = None) -> None:
        payload: Dict[str, Any] = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            payload["params"] = params
        headers = {"Content-Type": "application/json"}
        if self.session_id:
            headers["Mcp-Session-Id"] = self.session_id
        r = requests.post(self.url, json=payload, headers=headers, timeout=10)
        assert r.status_code == 202, f"Expected 202 for notification, got {r.status_code}"

    def initialize(self) -> Dict[str, Any]:
        resp = self.request("initialize", {"protocolVersion": "2025-03-26", "clientInfo": {"name": "pytest-http", "version": "1.0"}})
        assert self.session_id is not None, "Server must assign Mcp-Session-Id on initialize"
        self.notify("notifications/initialized")
        return resp["result"]

    def call_tool(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        resp = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        assert "error" not in resp, f"JSON-RPC error calling {name}: {resp}"
        return resp["result"]

    def call_tool_json(self, name: str, arguments: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        res = self.call_tool(name, arguments)
        assert not res.get("isError", False), f"Tool {name} returned isError=True: {res}"
        return json.loads(res["content"][0]["text"])


@pytest.fixture(scope="module")
def game_dir() -> Path:
    if not (DEFAULT_GAME_DIR / "content.vfx").exists():
        pytest.skip(f"Metro test game folder not found: {DEFAULT_GAME_DIR}")
    return DEFAULT_GAME_DIR


@pytest.fixture(scope="module")
def stdio_mcp():
    assert METROEX_EXE.exists(), f"Missing built binary: {METROEX_EXE}"
    client = StdioMcpClient(METROEX_EXE)
    client.initialize()
    yield client
    client.close()


@pytest.fixture(scope="module")
def live_gui_mcp():
    assert METROEX_EXE.exists(), f"Missing built binary: {METROEX_EXE}"
    ARTIFACTS_DIR.mkdir(parents=True, exist_ok=True)
    port = find_free_port()
    proc = subprocess.Popen(
        [str(METROEX_EXE), "--mcp", "--mcp-port", str(port)],
        cwd=str(METROEX_EXE.parent),
    )
    client = HttpMcpClient(f"http://127.0.0.1:{port}")
    orig_lang = "en"
    try:
        client.wait_ready(timeout_s=20.0)
        client.initialize()
        try:
            st = client.call_tool_json("app_get_state")
            orig_lang = str(
                st.get("settings", {}).get("ui", {}).get("uiLanguage")
                or st.get("gui", {}).get("uiLanguage")
                or "en"
            ).lower()
            if orig_lang != "en":
                client.call_tool_json("ui_interact", {"action": "click", "target": "langEnglishMenuItem"})
                time.sleep(0.15)
        except Exception:
            pass
        yield client, proc, port
    finally:
        if orig_lang == "ru" and proc.poll() is None:
            try:
                client.call_tool_json("ui_interact", {"action": "click", "target": "langRussianMenuItem"})
                time.sleep(0.1)
            except Exception:
                pass
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)
