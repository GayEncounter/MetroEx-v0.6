"""Live GUI Visual & UI-Tree Audit: Welcome Creators Card + AboutDlg v0.6 (RU/EN, 100%/150%)."""

import base64
import io
import time
from pathlib import Path

from PIL import Image

ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\credits_v06")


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


def test_welcome_creators_card_and_about_v06_visual_audit(live_gui_mcp):
    """Audit startup Welcome Creators card + AboutDlg v0.6 across RU 100%, RU 150%, EN 100%."""
    client, _, _ = live_gui_mcp

    st = client.call_tool_json("app_get_state", {})
    assert "0.6" in st.get("appVersion", ""), f"Expected v0.6 in appVersion: {st.get('appVersion')}"
    assert "KarpKarpovich" in st.get("appVersion", "")
    assert "Gemini 4 Neon Extra High" in st.get("appVersion", "")

    welcome_links = [
        "lnkWelIOrange",
        "lnkWelAbram",
        "lnkWelSlik",
        "lnkWelSkyLoader",
        "lnkWelShoker",
        "lnkWelMetroTools",
        "lnkWelEmail",
    ]
    about_links = [
        "lnkAboutIOrange",
        "lnkAboutAbram",
        "lnkAboutSlik",
        "lnkAboutSkyLoader",
        "lnkAboutShoker",
        "lnkAboutMetroTools",
        "lnkAboutEmail",
    ]

    for lang, scale, tag in [("ru", 100, "ru_100"), ("ru", 150, "ru_150"), ("en", 100, "en_100")]:
        client.call_tool_json("viewer_set_options", {"ui_language": lang, "ui_scale_pct": scale})
        time.sleep(0.25)

        # 1. Startup Welcome screen (no archive loaded): verify pnlWelcomeCredits ABOVE pnlWelcomeCard
        tree = client.call_tool_json("app_get_ui_tree", {"max_depth": 16})
        idx: dict[str, dict] = {}
        _index_tree(tree, idx)

        assert "pnlWelcomeCredits" in idx and idx["pnlWelcomeCredits"]["visible"] is True
        assert "pnlWelcomeCard" in idx and idx["pnlWelcomeCard"]["visible"] is True
        cb = idx["pnlWelcomeCredits"]["bounds"]
        wb = idx["pnlWelcomeCard"]["bounds"]
        assert cb["y"] + cb["h"] <= wb["y"] + 1, f"[{tag}] Credits card not above Welcome card: {cb} vs {wb}"
        assert cb["w"] == wb["w"], f"[{tag}] Card width mismatch: {cb['w']} vs {wb['w']}"

        ov_c = _find_sibling_overlaps(idx["pnlWelcomeCredits"], margin=1)
        assert not ov_c, f"[{tag}] Overlap inside pnlWelcomeCredits: {ov_c}"
        for ch in idx["pnlWelcomeCredits"].get("children", []):
            if ch.get("visible", False):
                _assert_inside_bounds(ch, idx["pnlWelcomeCredits"], f"welcome_credits_{tag}", tol=6)

        for ln in welcome_links:
            assert ln in idx and idx[ln]["visible"] is True, f"[{tag}] Missing link {ln}"
        assert "Gemini 4 Neon Extra High" in idx["lblWelcomeGemini"].get("text", "")
        assert idx["lblWelKarpNick"].get("text") == "KarpKarpovich"
        assert "v0.6" in idx["lblWelcomeCreditsHeader"].get("text", "")
        assert "v0.6" in idx["lblWelcomeHeaderStrip"].get("text", "")

        _save_both(client, "window", f"credits_01_welcome_{tag}.png")

        # 2. AboutDlg v0.6
        r_about = client.call_tool_json("ui_interact", {"action": "open_dialog", "target": "about"})
        assert r_about.get("ok"), f"open_dialog about failed: {r_about}"
        time.sleep(0.25)

        tree_a = client.call_tool_json("app_get_ui_tree", {"max_depth": 12})
        dlg_a = tree_a.get("activeDialog")
        assert dlg_a is not None, f"[{tag}] AboutDlg missing"
        idx_a: dict[str, dict] = {}
        _index_tree(dlg_a, idx_a)

        assert "pnlAboutContent" in idx_a
        ov_a = _find_sibling_overlaps(idx_a["pnlAboutContent"], margin=1)
        assert not ov_a, f"[{tag}] Overlap inside AboutDlg pnlAboutContent: {ov_a}"
        for ch in idx_a["pnlAboutContent"].get("children", []):
            if ch.get("visible", False):
                _assert_inside_bounds(ch, idx_a["pnlAboutContent"], f"about_{tag}", tol=6)

        assert idx_a["lblAboutVersion"].get("text") == "v0.6"
        assert idx_a["lblAboutKarpNick"].get("text") == "KarpKarpovich"
        assert "Gemini 4 Neon Extra High" in idx_a["lblAboutGemini"].get("text", "")
        for ln in about_links:
            assert ln in idx_a and idx_a[ln]["visible"] is True, f"[{tag}] Missing AboutDlg link {ln}"

        _save_both(client, "dialog", f"credits_02_about_{tag}.png")

        client.call_tool_json("ui_interact", {"action": "close_dialog"})
        time.sleep(0.15)

    client.call_tool_json("viewer_set_options", {"ui_language": "ru", "ui_scale_pct": 100})
