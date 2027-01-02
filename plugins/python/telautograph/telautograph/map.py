"""A map of a grid, as a picture for a board's background.

Fetches OpenTopoMap tiles centred on a grid, stitches them into a single
1024 x 768 PNG (under Ragtime's 2 MB limit) with an attribution strip along
the bottom, and saves it in the received folder. The board then wears the
picture, the same as any other picture from that folder.
"""

import math
import os
import re
import struct
import urllib.request
import zlib

from .received import MAX_IMAGE_BYTES, default_folder

CANVAS_W = 1024
CANVAS_H = 768
TILE_SIZE = 256
_PNG_SIG = b"\x89PNG\r\n\x1a\n"

USER_AGENT = "Ragtime-Telautograph-Plugin/1.0"
TILE_URLS = [
    "https://" + "tile.openmaps.fr/opentopomap/{z}/{x}/{y}.png",
    "https://" + "a.tile.opentopomap.org/{z}/{x}/{y}.png",
]


def grid_to_latlon(grid):
    """Converts a 4, 6, or 8-character Maidenhead grid locator to center (lat, lon)."""
    g = grid.strip().upper()
    if len(g) not in (4, 6, 8):
        raise ValueError("Invalid Maidenhead grid locator: %s" % grid)
    if not ("A" <= g[0] <= "R" and "A" <= g[1] <= "R"):
        raise ValueError("Invalid Maidenhead grid locator: %s" % grid)
    if not (g[2].isdigit() and g[3].isdigit()):
        raise ValueError("Invalid Maidenhead grid locator: %s" % grid)
    if len(g) >= 6 and not ("A" <= g[4] <= "X" and "A" <= g[5] <= "X"):
        raise ValueError("Invalid Maidenhead grid locator: %s" % grid)
    if len(g) >= 8 and not (g[6].isdigit() and g[7].isdigit()):
        raise ValueError("Invalid Maidenhead grid locator: %s" % grid)

    lon = (ord(g[0]) - ord("A")) * 20.0 - 180.0
    lat = (ord(g[1]) - ord("A")) * 10.0 - 90.0
    lon += int(g[2]) * 2.0
    lat += int(g[3]) * 1.0

    lon_size = 2.0
    lat_size = 1.0

    if len(g) >= 6:
        lon += (ord(g[4]) - ord("A")) * (2.0 / 24.0)
        lat += (ord(g[5]) - ord("A")) * (1.0 / 24.0)
        lon_size = 2.0 / 24.0
        lat_size = 1.0 / 24.0

    if len(g) >= 8:
        lon += int(g[6]) * (lon_size / 10.0)
        lat += int(g[7]) * (lat_size / 10.0)
        lon_size /= 10.0
        lat_size /= 10.0

    return lat + lat_size / 2.0, lon + lon_size / 2.0


_FONT_5X7 = {
    " ": (0, 0, 0, 0, 0, 0, 0),
    "(": (2, 4, 8, 8, 8, 4, 2),
    ")": (8, 4, 2, 2, 2, 4, 8),
    ",": (0, 0, 0, 0, 4, 4, 8),
    "-": (0, 0, 0, 14, 0, 0, 0),
    ":": (0, 4, 4, 0, 4, 4, 0),
    "|": (4, 4, 4, 4, 4, 4, 4),
    "©": (14, 17, 23, 21, 23, 17, 14),
    "A": (4, 10, 17, 17, 31, 17, 17),
    "B": (30, 17, 17, 30, 17, 17, 30),
    "C": (14, 17, 16, 16, 16, 17, 14),
    "M": (17, 27, 21, 21, 17, 17, 17),
    "O": (14, 17, 17, 17, 17, 17, 14),
    "P": (30, 17, 17, 30, 16, 16, 16),
    "R": (30, 17, 17, 30, 20, 18, 17),
    "S": (15, 16, 16, 14, 1, 1, 30),
    "T": (31, 4, 4, 4, 4, 4, 4),
    "Y": (17, 17, 10, 4, 4, 4, 4),
    "a": (0, 0, 14, 1, 15, 17, 15),
    "b": (16, 16, 30, 17, 17, 17, 30),
    "c": (0, 0, 14, 16, 16, 16, 14),
    "d": (1, 1, 15, 17, 17, 17, 15),
    "e": (0, 0, 14, 17, 31, 16, 14),
    "i": (4, 0, 12, 4, 4, 4, 14),
    "l": (12, 4, 4, 4, 4, 4, 14),
    "m": (0, 0, 26, 21, 21, 21, 21),
    "n": (0, 0, 30, 17, 17, 17, 17),
    "o": (0, 0, 14, 17, 17, 17, 14),
    "p": (0, 0, 30, 17, 17, 30, 16),
    "r": (0, 0, 22, 25, 16, 16, 16),
    "s": (0, 0, 15, 16, 14, 1, 30),
    "t": (8, 8, 28, 8, 8, 9, 6),
    "u": (0, 0, 17, 17, 17, 19, 13),
    "y": (0, 0, 17, 17, 15, 1, 14),
}


def _draw_attribution(canvas):
    """Blends a crisp attribution banner onto the bottom-right corner of the canvas."""
    text = "map data: © OpenStreetMap contributors | DEM: SRTM, Sonny | map style: © OpenTopoMap (CC-BY-SA)"
    glyph_w, glyph_h, gap = 5, 7, 1
    pad_x, pad_y = 6, 4

    text_w = len(text) * (glyph_w + gap) - gap
    box_w = text_w + pad_x * 2
    box_h = glyph_h + pad_y * 2

    x0 = max(0, CANVAS_W - box_w)
    y0 = max(0, CANVAS_H - box_h)

    # Blend a light translucent white strip (75% white) so underlying map contours stay faintly visible
    for y in range(y0, CANVAS_H):
        row_base = y * CANVAS_W * 3
        for x in range(x0, CANVAS_W):
            idx = row_base + x * 3
            canvas[idx] = (canvas[idx] + 255 * 3) >> 2
            canvas[idx + 1] = (canvas[idx + 1] + 255 * 3) >> 2
            canvas[idx + 2] = (canvas[idx + 2] + 255 * 3) >> 2

    # Draw dark slate text pixels
    cursor_x = x0 + pad_x
    text_y = y0 + pad_y
    for ch in text:
        rows = _FONT_5X7.get(ch, _FONT_5X7[" "])
        for ry, bits in enumerate(rows):
            py = text_y + ry
            if py >= CANVAS_H:
                continue
            row_base = py * CANVAS_W * 3
            for rx in range(glyph_w):
                if bits & (1 << (glyph_w - 1 - rx)):
                    px = cursor_x + rx
                    if 0 <= px < CANVAS_W:
                        idx = row_base + px * 3
                        canvas[idx] = 30
                        canvas[idx + 1] = 30
                        canvas[idx + 2] = 30
        cursor_x += glyph_w + gap


def map_name(grid):
    """The file name for a map of `grid`: telautograph_map_<grid>.png."""
    return "telautograph_map_%s.png" % re.sub(r"[^A-Za-z0-9]", "_", grid.strip().upper())


def fetch_board_map_png(lat, lon, radius_km, grid, cache_dir, out_folder=None):
    """
    Fetches OpenTopoMap tiles centred on (lat, lon) covering radius_km,
    stitches them into a single 1024x768 PNG under 2 MB, and saves it in
    `out_folder` (default: the received folder) as `map_name(grid)`.
    Returns the path saved.
    """
    z = _pick_zoom(lat, radius_km)
    cx_px, cy_px = _latlon_to_world_px(lat, lon, z)

    left_px = int(round(cx_px - CANVAS_W / 2))
    top_px = int(round(cy_px - CANVAS_H / 2))

    min_tx = left_px // TILE_SIZE
    max_tx = (left_px + CANVAS_W - 1) // TILE_SIZE
    min_ty = top_px // TILE_SIZE
    max_ty = (top_px + CANVAS_H - 1) // TILE_SIZE

    n_tiles = 1 << z
    canvas = bytearray([235] * (CANVAS_W * CANVAS_H * 3))
    os.makedirs(cache_dir, exist_ok=True)

    fetched = 0
    last_error = None
    for ty in range(min_ty, max_ty + 1):
        if ty < 0 or ty >= n_tiles:
            continue
        for tx in range(min_tx, max_tx + 1):
            wrapped_tx = tx % n_tiles
            tile_bytes = _get_tile(z, wrapped_tx, ty, cache_dir)
            if not tile_bytes:
                continue

            tile_rgb = _decode_png_to_rgb(tile_bytes)
            if not tile_rgb:
                continue

            fetched += 1
            tile_world_x = tx * TILE_SIZE
            tile_world_y = ty * TILE_SIZE

            for py in range(TILE_SIZE):
                cy = tile_world_y + py - top_px
                if cy < 0 or cy >= CANVAS_H:
                    continue
                for px in range(TILE_SIZE):
                    cx = tile_world_x + px - left_px
                    if cx < 0 or cx >= CANVAS_W:
                        continue
                    src_idx = (py * TILE_SIZE + px) * 3
                    dst_idx = (cy * CANVAS_W + cx) * 3
                    canvas[dst_idx : dst_idx + 3] = tile_rgb[src_idx : src_idx + 3]

    if fetched == 0:
        message = "no map tiles could be fetched or decoded"
        if last_error:
            message += " (%s)" % last_error
        raise RuntimeError(message + " -- check internet or the tile server")

    target_dir = out_folder or default_folder()
    os.makedirs(target_dir, exist_ok=True)
    out_path = os.path.join(target_dir, map_name(grid))

    # Copyright
    _draw_attribution(canvas)
    png_data = _encode_rgb_to_png(canvas, CANVAS_W, CANVAS_H)

    if len(png_data) > MAX_IMAGE_BYTES:
        raise ValueError("generated map PNG (%d bytes) exceeds Ragtime's 2 MB limit" % len(png_data))

    with open(out_path, "wb") as f:
        f.write(png_data)

    return out_path


def _pick_zoom(lat, radius_km):
    target_meters_per_px = (radius_km * 2000.0) / CANVAS_H
    lat_rad = math.radians(max(-85.0, min(85.0, lat)))
    z_float = math.log2((40075016.686 * math.cos(lat_rad)) / (TILE_SIZE * target_meters_per_px))
    return max(1, min(17, int(math.floor(z_float))))


def _latlon_to_world_px(lat, lon, z):
    lat = max(-85.05112878, min(85.05112878, lat))
    n = (1 << z) * TILE_SIZE
    x = (lon + 180.0) / 360.0 * n
    lat_rad = math.radians(lat)
    y = (1.0 - math.asinh(math.tan(lat_rad)) / math.pi) / 2.0 * n
    return x, y


def _get_tile(z, x, y, cache_dir):
    tile_path = os.path.join(cache_dir, "%d_%d_%d.png" % (z, x, y))
    if os.path.exists(tile_path):
        try:
            with open(tile_path, "rb") as f:
                return f.read()
        except OSError:
            pass

    last_error = None
    for template in TILE_URLS:
        url = template.format(z=z, x=x, y=y)
        req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=8) as resp:
                data = resp.read()
                if data.startswith(_PNG_SIG):
                    tmp = tile_path + ".new"
                    try:
                        with open(tmp, "wb") as f:
                            f.write(data)
                        os.replace(tmp, tile_path)
                    except OSError:
                        pass
                    return data
        except Exception as e:
            last_error = str(e)
    return None


def _decode_png_to_rgb(data):
    if not data.startswith(_PNG_SIG):
        return None
    pos = 8
    idat = bytearray()
    palette = []
    width = height = bit_depth = color_type = 0

    while pos < len(data):
        length = struct.unpack(">I", data[pos : pos + 4])[0]
        chunk_type = data[pos + 4 : pos + 8]
        chunk_data = data[pos + 8 : pos + 8 + length]
        pos += 12 + length

        if chunk_type == b"IHDR":
            width, height, bit_depth, color_type, _, _, _ = struct.unpack(">IIBBBBB", chunk_data)
            if width != TILE_SIZE or height != TILE_SIZE or bit_depth != 8:
                return None
        elif chunk_type == b"PLTE":
            palette = [chunk_data[i : i + 3] for i in range(0, len(chunk_data), 3)]
        elif chunk_type == b"IDAT":
            idat.extend(chunk_data)
        elif chunk_type == b"IEND":
            break

    try:
        raw = zlib.decompress(bytes(idat))
    except zlib.error:
        return None
    channels = {2: 3, 3: 1, 6: 4}.get(color_type)
    if not channels:
        return None

    stride = width * channels
    out = bytearray(width * height * 3)
    prev_row = bytearray(stride)
    idx = 0

    for y in range(height):
        ftype = raw[idx]
        idx += 1
        row = bytearray(raw[idx : idx + stride])
        idx += stride

        if ftype == 1:
            for i in range(channels, stride):
                row[i] = (row[i] + row[i - channels]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev_row[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                row[i] = (row[i] + ((a + prev_row[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                b = prev_row[i]
                c = prev_row[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF

        prev_row = row
        row_out_base = y * width * 3
        for x in range(width):
            if color_type == 3:
                out[row_out_base + x * 3 : row_out_base + x * 3 + 3] = palette[row[x]]
            elif color_type == 2:
                out[row_out_base + x * 3 : row_out_base + x * 3 + 3] = row[x * 3 : x * 3 + 3]
            elif color_type == 6:
                out[row_out_base + x * 3 : row_out_base + x * 3 + 3] = row[x * 4 : x * 4 + 3]

    return out


def _encode_rgb_to_png(rgb, width, height):
    raw_scanlines = bytearray()
    stride = width * 3
    for y in range(height):
        row = rgb[y * stride : (y + 1) * stride]
        filtered = bytearray(stride + 1)
        filtered[0] = 1
        filtered[1:4] = row[0:3]
        for i in range(3, stride):
            filtered[i + 1] = (row[i] - row[i - 3]) & 0xFF
        raw_scanlines.extend(filtered)

    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    compressed = zlib.compress(bytes(raw_scanlines), level=6)
    return _PNG_SIG + chunk(b"IHDR", ihdr) + chunk(b"IDAT", compressed) + chunk(b"IEND", b"")


__all__ = ["grid_to_latlon", "fetch_board_map_png", "map_name", "CANVAS_W", "CANVAS_H", "TILE_SIZE"]
