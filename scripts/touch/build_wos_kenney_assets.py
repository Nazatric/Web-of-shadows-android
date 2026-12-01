#!/usr/bin/env python3
"""Refreshes third_party/kenney-mobile-controls/ from the Kenney asset packs and
renders crisp 128x128 anti-aliased white Web of Shadows action icons matching Kenney's style.

Run from repo root whenever updating icons or switching Kenney button styles:
  python3 scripts/touch/build_wos_kenney_assets.py
"""

from __future__ import annotations

import math
import pathlib
import struct
import zipfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
MC_ZIP = ROOT / "mobile-controls-1.zip"
GI_ZIP = ROOT / "kenney_game-icons.zip"
DEST = ROOT / "third_party" / "kenney-mobile-controls"

STYLE_FOLDER = "Sprites/Style G/Large (2\u00d7)/"
HIGHLIGHT_FOLDER = "Sprites/Highlights A/Large (2\u00d7)/"
MC_ICONS_FOLDER = "Sprites/Icons/Large (2\u00d7)/"
GI_ICONS_FOLDER = "PNG/White/2x/"


def write_rgba_png(path: pathlib.Path, size: int, sample_fn) -> None:
    """Renders an anti-aliased 128x128 RGBA8 white PNG using 4x4 supersampling."""
    sub = 4
    inv_sub = 1.0 / sub
    inv_n = 1.0 / (sub * sub)
    buf = bytearray(size * size * 4)
    for py in range(size):
        for px in range(size):
            cov = 0.0
            for sy in range(sub):
                y = ((py + (sy + 0.5) * inv_sub) / size) * 2.0 - 1.0
                for sx in range(sub):
                    x = ((px + (sx + 0.5) * inv_sub) / size) * 2.0 - 1.0
                    cov += 1.0 if sample_fn(x, y) else 0.0
            a = int(round(max(0.0, min(1.0, cov * inv_n)) * 255.0))
            o = (py * size + px) * 4
            buf[o] = 255
            buf[o + 1] = 255
            buf[o + 2] = 255
            buf[o + 3] = a

    raw = b"".join(b"\x00" + bytes(buf[y * size * 4 : (y + 1) * size * 4]) for y in range(size))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def dist_seg(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    denom = vx * vx + vy * vy
    t = 0.0 if denom == 0.0 else max(0.0, min(1.0, (wx * vx + wy * vy) / denom))
    dx, dy = px - (ax + t * vx), py - (ay + t * vy)
    return math.hypot(dx, dy)


def in_poly(px: float, py: float, pts: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(pts)
    for i in range(n):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % n]
        if (y1 > py) != (y2 > py) and px < (x2 - x1) * (py - y1) / (y2 - y1 + 1e-12) + x1:
            inside = not inside
    return inside


def icon_wos_swing(x: float, y: float) -> bool:
    # Diagonal web anchor line from top-right to swinging pendulum node + smooth swing arc below.
    if dist_seg(x, y, -0.05, 0.25, 0.56, -0.62) < 0.065:
        return True
    # Curved pendulum sweep arc centered around (0.12, -0.22)
    r = math.hypot(x - 0.12, y + 0.22)
    ang = math.degrees(math.atan2(y + 0.22, x - 0.12))
    if 0.62 <= r <= 0.78 and 42.0 <= ang <= 145.0:
        return True
    # Arrowhead tangent along upper-right tip of the swing arc
    if in_poly(x, y, [(0.74, 0.14), (0.46, 0.34), (0.46, 0.10)]):
        return True
    # Dynamic orb at swing point
    return math.hypot(x + 0.08, y - 0.24) < 0.14


def icon_wos_web(x: float, y: float) -> bool:
    # Bold 8-spoke stylized spider-web readable at mobile icon scale.
    r = math.hypot(x, y)
    if r > 0.78:
        return False
    for k in range(8):
        ang = k * (math.pi / 4.0)
        if dist_seg(x, y, 0.0, 0.0, 0.72 * math.cos(ang), 0.72 * math.sin(ang)) < 0.045:
            return True
    # Two scalloped octagons: inner ring & outer ring
    a = (math.atan2(y, x) + math.pi) % (math.pi / 4.0) - (math.pi / 8.0)
    scallop = 1.0 - 0.12 * math.cos(a * 4.0)
    eff_r = r / scallop
    if abs(eff_r - 0.33) < 0.042 or abs(eff_r - 0.64) < 0.046:
        return True
    return r < 0.08


def icon_wos_webstrike(x: float, y: float) -> bool:
    # Fast angled web-dash spear striking into an impact target ring.
    if dist_seg(x, y, -0.62, 0.52, 0.28, -0.24) < 0.068:
        return True
    if in_poly(x, y, [(0.44, -0.38), (0.14, -0.28), (0.30, -0.10)]):
        return True
    # Impact ring at upper-right target
    r = math.hypot(x - 0.42, y + 0.36)
    if 0.23 <= r <= 0.32:
        return True
    # Speed lines
    if dist_seg(x, y, -0.68, 0.26, -0.32, -0.04) < 0.038:
        return True
    if dist_seg(x, y, -0.38, 0.60, -0.06, 0.34) < 0.038:
        return True
    return False


def icon_wos_melee(x: float, y: float) -> bool:
    # Stylized angled punch fist striking upper-right with impact rays.
    ang = math.radians(-28.0)
    ca, sa = math.cos(ang), math.sin(ang)
    u = ca * x - sa * y + 0.08
    v = sa * x + ca * y - 0.06
    # Compact palm block
    palm = (-0.42 <= u <= 0.42 and -0.22 <= v <= 0.28)
    # Rounded folded knuckle ridge (subtle scallops along top of fist)
    knuckle_ridge = False
    for kx in (-0.28, -0.09, 0.10, 0.28):
        if math.hypot(u - kx, v + 0.24) < 0.13:
            knuckle_ridge = True
    # Forearm / wrist cuff at bottom
    cuff = (-0.26 <= u <= 0.26 and 0.36 <= v <= 0.64)
    # Tucked thumb across lower-right front
    thumb = dist_seg(u, v, -0.34, 0.05, 0.06, -0.02) < 0.10
    # Dark crease separating folded fingers & thumb for unmistakable fist silhouette
    if abs(v + 0.11) < 0.028 and -0.38 <= u <= 0.38:
        return False
    if dist_seg(u, v, -0.36, 0.14, 0.08, 0.06) < 0.028:
        return False
    # Three sharp impact rays radiating off upper-right in original coords
    rays = (
        dist_seg(x, y, 0.38, -0.36, 0.72, -0.66) < 0.055
        or dist_seg(x, y, 0.46, -0.10, 0.78, -0.18) < 0.052
        or dist_seg(x, y, 0.16, -0.52, 0.30, -0.78) < 0.052
    )
    return palm or knuckle_ridge or cuff or thumb or rays


def icon_wos_suit(x: float, y: float) -> bool:
    # Iconic split Red/Symbiote dual mask emblem: circular medallion split down the middle,
    # hollow left side with bold Spider lens cutout; solid white right half with dark lens cutout!
    r = math.hypot(x, y)
    if r > 0.74:
        return False
    # Tilted triangular spider lenses (left & right symmetric)
    left_lens = in_poly(x, y, [(-0.14, -0.04), (-0.54, -0.30), (-0.42, 0.14)])
    right_lens = in_poly(x, y, [(0.14, -0.04), (0.54, -0.30), (0.42, 0.14)])
    if x < -0.03:
        # Left (Red/Light half): outer ring + solid glowing eye
        return r >= 0.59 or left_lens
    elif x > 0.03:
        # Right (Symbiote half): solid fill except glowing eye & outer rim
        return not right_lens
    return abs(r - 0.66) <= 0.08


def icon_wos_sense(x: float, y: float) -> bool:
    # Spider-Sense warning waves + center diamond core.
    if abs(x) + abs(y) < 0.26:
        return True
    for side in (-1.0, 1.0):
        px = x * side
        for rad in (0.42, 0.66):
            r = math.hypot(px - 0.02, y)
            ang = math.degrees(math.atan2(y, px - 0.02))
            if abs(r - rad) < 0.055 and -52.0 <= ang <= 52.0:
                return True
    return False


def main() -> None:
    if not MC_ZIP.exists() or not GI_ZIP.exists():
        raise SystemExit(f"Missing Kenney zips in {ROOT}")
    DEST.mkdir(parents=True, exist_ok=True)

    extracted = 0
    with zipfile.ZipFile(MC_ZIP) as z:
        for name in ("License.txt", "README.md"):
            if name in z.namelist():
                out = "LICENSE.txt" if name == "License.txt" else name
                (DEST / out).write_bytes(z.read(name))
        for member in z.namelist():
            if not member.endswith(".png"):
                continue
            for prefix in (STYLE_FOLDER, HIGHLIGHT_FOLDER, MC_ICONS_FOLDER):
                if member.startswith(prefix):
                    filename = member[len(prefix) :]
                    if "/" in filename or not filename:
                        continue
                    (DEST / filename).write_bytes(z.read(member))
                    extracted += 1
                    break

    gi_map = {
        "fastForward.png": "icon_skip.png",
        "return.png": "icon_back.png",
        "menuGrid.png": "icon_map.png",
        "buttonStart.png": "icon_game_start.png",
    }
    with zipfile.ZipFile(GI_ZIP) as z:
        for src_name, dst_name in gi_map.items():
            full = GI_ICONS_FOLDER + src_name
            if full in z.namelist():
                (DEST / dst_name).write_bytes(z.read(full))
                extracted += 1

    custom_icons = {
        "icon_wos_swing.png": icon_wos_swing,
        "icon_wos_web.png": icon_wos_web,
        "icon_wos_webstrike.png": icon_wos_webstrike,
        "icon_wos_melee.png": icon_wos_melee,
        "icon_wos_suit.png": icon_wos_suit,
        "icon_wos_sense.png": icon_wos_sense,
    }
    for filename, fn in custom_icons.items():
        write_rgba_png(DEST / filename, 128, fn)

    print(f"Updated {DEST.relative_to(ROOT)}: {extracted} Kenney PNGs + {len(custom_icons)} custom icons")


if __name__ == "__main__":
    main()
