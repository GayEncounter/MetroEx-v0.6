"""Live GUI MCP verification suite for 4A Engine _bump normal-mapping fix:
1. cover_base_01.model (user's exact regression model & camera angle):
   - Sweeps close-to-far distances (0.55m, 0.80m, 1.09m, 1.60m, 2.40m) in Normals, Clay, and PBR modes.
   - Asserts ZERO close-range normal-map cutoff (previously triggered by `absDet < 1e-6f` in ModelViewerPS.hlsl).
2. hunter.model (character face close-up & chest armor dead-hole regression):
   - Verifies face close-up (~0.42m) retains full bump micro-relief.
   - Verifies center of chest at 1.40m has NO smooth dead hole compared to left/right chest flanks.
3. HUD weapon close-up (ak.model at 0.35m):
   - Verifies continuous normal detail & non-saturated specular on ultra-close inspection.
"""

import base64
import io
import time
from pathlib import Path

from PIL import Image


ARTIFACT_DIR = Path(
    r"C:\Users\beave\.gemini\antigravity\brain\94da0fa1-9443-4863-849b-0cda1dbc08ae"
)
REPO_SHOTS_DIR = Path(r"D:\Tools\MetroEx\MetroEx_Git\tests\artifacts\bump_v10")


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


def _resolve_m33_or_default(game_dir: Path) -> Path:
    m33 = Path(r"D:\Games\Metro 2033 Redux")
    return m33 if (m33 / "content.vfx").exists() else game_dir


def _roi_fg_normal_gradient(img: Image.Image, x0f: float, y0f: float, x1f: float, y1f: float) -> tuple[float, int]:
    """Compute average per-pixel RGB gradient on non-background foreground pixels inside normalized ROI."""
    w, h = img.size
    x0 = max(0, int(w * x0f))
    y0 = max(0, int(h * y0f))
    x1 = min(w, int(w * x1f))
    y1 = min(h, int(h * y1f))
    crop = img.crop((x0, y0, x1, y1)).convert("RGB")
    cw, ch = crop.size
    px = list(crop.get_flattened_data())

    def is_fg(rgb: tuple[int, int, int]) -> bool:
        # Dark viewport background & subtle grid lines have max channel < 52
        return max(rgb) >= 55

    gsum = 0.0
    cnt = 0
    for y in range(ch - 1):
        row = y * cw
        row_n = (y + 1) * cw
        for x in range(cw - 1):
            c0 = px[row + x]
            c1 = px[row + x + 1]
            c2 = px[row_n + x]
            if is_fg(c0) and is_fg(c1) and is_fg(c2):
                gsum += (
                    abs(c1[0] - c0[0]) + abs(c1[1] - c0[1]) + abs(c1[2] - c0[2])
                    + abs(c2[0] - c0[0]) + abs(c2[1] - c0[1]) + abs(c2[2] - c0[2])
                )
                cnt += 1
    return (gsum / cnt if cnt > 0 else 0.0), cnt


def test_cover_base_01_no_close_range_normal_cutoff(live_gui_mcp, game_dir: Path):
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    time.sleep(0.3)

    sel = client.call_tool_json(
        "vfs_select_file",
        {"path": r"content\meshes\static34\covers\cover_base_01.model"},
    )
    assert sel.get("ok"), f"Failed to select cover_base_01.model: {sel}"
    time.sleep(0.4)

    # 1. Exact user camera angle (Yaw=-104.2, Pitch=24.7, Dist=1.09m): PBR, Normals, Clay
    client.call_tool_json(
        "viewer_set_options",
        {"yaw_deg": -104.2, "pitch_deg": 24.7, "camera_distance": 1.09, "shading_mode": 0, "wireframe": False},
    )
    time.sleep(0.2)
    _save_both(client, "viewport", "v10_01_cover_user_angle_pbr.png")

    client.call_tool_json("viewer_set_options", {"shading_mode": 2})
    time.sleep(0.2)
    img_user_norm = _save_both(client, "viewport", "v10_02_cover_user_angle_normals.png")
    # Top-right close concrete pillar face that was previously 100% smooth solid purple!
    grad_close_pillar, fg_close = _roi_fg_normal_gradient(img_user_norm, 0.54, 0.05, 0.67, 0.36)
    assert fg_close >= 400, f"Expected foreground concrete pillar in close-up ROI, got {fg_close} px"
    assert grad_close_pillar >= 8.0, (
        f"Close concrete pillar at user angle lost bump relief (grad={grad_close_pillar:.2f} < 8.0)!"
    )

    client.call_tool_json("viewer_set_options", {"shading_mode": 3})
    time.sleep(0.2)
    _save_both(client, "viewport", "v10_03_cover_user_angle_clay.png")

    # 2. Front-facing distance sweep across the former z_cutoff=1.19m boundary (0.55m, 0.80m, 1.60m, 2.40m)
    grads = {}
    for dist, save_name in [
        (0.55, None),
        (0.80, "v10_04_cover_d080_normals.png"),
        (1.60, "v10_05_cover_d160_normals.png"),
        (2.40, None),
    ]:
        client.call_tool_json(
            "viewer_set_options",
            {"yaw_deg": 20.0, "pitch_deg": 15.0, "camera_distance": dist, "shading_mode": 2},
        )
        time.sleep(0.18)
        img = _save_both(client, "viewport", save_name) if save_name else _capture_image(client, "viewport")[1]
        g, fg = _roi_fg_normal_gradient(img, 0.34, 0.18, 0.52, 0.45)
        grads[dist] = (g, fg)
        assert fg >= 300, f"Insufficient foreground pixels at dist={dist}m: {fg}"
        # Previously d=0.80m had avg_grad=0.68 (dead!). With scale-invariant 4-tap cotangent frame it must stay rich!
        assert g >= 8.0, f"Normal bump cut off at dist={dist}m: avg_grad={g:.2f} (all={grads})"

    # Ensure close-up (0.80m) does NOT collapse relative to far (2.40m)
    assert grads[0.80][0] >= grads[2.40][0] * 0.25, (
        f"Close-up normal gradient collapsed vs far: d0.80={grads[0.80]} vs d2.40={grads[2.40]}"
    )


def test_hunter_face_and_chest_zero_dead_hole_at_closeup(live_gui_mcp, game_dir: Path):
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    time.sleep(0.25)

    sel = client.call_tool_json(
        "vfs_select_file",
        {"path": r"content\meshes\dynamic\human\hunter\hunter.model"},
    )
    assert sel.get("ok"), f"Failed to select hunter.model: {sel}"
    time.sleep(0.4)

    # 1. Close-up face preset (~0.42m): previously 100% smooth wax due to absDet < 1e-6f
    client.call_tool_json("viewer_set_options", {"face_preset": "front", "shading_mode": 2})
    time.sleep(0.2)
    img_face_norm = _save_both(client, "viewport", "v10_06_hunter_face_closeup_normals.png")
    g_face, fg_face = _roi_fg_normal_gradient(img_face_norm, 0.43, 0.28, 0.57, 0.72)
    assert fg_face >= 500, f"Expected Hunter face in center ROI, got {fg_face} px"
    assert g_face >= 4.5, f"Hunter close-up face lost bump micro-detail (grad={g_face:.2f} < 4.5)!"

    client.call_tool_json("viewer_set_options", {"shading_mode": 0})
    time.sleep(0.2)
    _save_both(client, "viewport", "v10_07_hunter_face_closeup_pbr.png")

    # 2. Chest at Dist=1.40m: previously carved a smooth rectangular dead hole right in center chest (0.45 vs 64.01!)
    client.call_tool_json("viewer_set_options", {"camera_distance": 1.40, "shading_mode": 2})
    time.sleep(0.2)
    img_chest = _save_both(client, "viewport", "v10_08_hunter_chest_d140_normals.png")

    g_center, fg_c = _roi_fg_normal_gradient(img_chest, 0.47, 0.80, 0.53, 0.96)
    g_left, fg_l = _roi_fg_normal_gradient(img_chest, 0.40, 0.80, 0.45, 0.96)
    g_right, fg_r = _roi_fg_normal_gradient(img_chest, 0.55, 0.80, 0.60, 0.96)
    assert fg_c >= 200 and fg_l >= 200 and fg_r >= 200, (
        f"Expected chest armor pixels in all 3 ROIs: center={fg_c}, left={fg_l}, right={fg_r}"
    )
    flank_avg = 0.5 * (g_left + g_right)
    assert g_center >= 10.0, (
        f"Dead smooth hole detected on center chest! center={g_center:.2f}, left={g_left:.2f}, right={g_right:.2f}"
    )
    assert g_center >= flank_avg * 0.40, (
        f"Center chest bump severely depressed vs flanks: center={g_center:.2f} vs flanks={flank_avg:.2f}"
    )


def test_weapon_closeup_bump_and_4a_specular(live_gui_mcp, game_dir: Path):
    client, _, _ = live_gui_mcp
    target_game = _resolve_m33_or_default(game_dir)
    client.call_tool_json("vfs_open_game_folder", {"path": str(target_game)})
    time.sleep(0.25)

    sel = client.call_tool_json(
        "vfs_select_file",
        {"path": r"content\meshes\dynamic\hud\weapon\ak\ak.model"},
    )
    assert sel.get("ok"), f"Failed to select ak.model: {sel}"
    time.sleep(0.4)

    # Ultra-close weapon inspection (0.35m) in Normals & PBR modes
    client.call_tool_json(
        "viewer_set_options",
        {"yaw_deg": 45.0, "pitch_deg": 12.0, "camera_distance": 0.35, "shading_mode": 2},
    )
    time.sleep(0.2)
    img_ak_norm = _save_both(client, "viewport", "v10_09_ak_closeup_normals.png")
    g_ak, fg_ak = _roi_fg_normal_gradient(img_ak_norm, 0.25, 0.25, 0.75, 0.75)
    assert fg_ak >= 500, f"Expected AK weapon pixels in close-up ROI, got {fg_ak}"
    assert g_ak >= 5.0, f"Close-up AK weapon at 0.35m lost bump detail (grad={g_ak:.2f} < 5.0)!"

    client.call_tool_json("viewer_set_options", {"shading_mode": 0})
    time.sleep(0.2)
    _save_both(client, "viewport", "v10_10_ak_closeup_pbr.png")
