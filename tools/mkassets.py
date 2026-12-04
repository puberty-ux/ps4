#!/usr/bin/env python3
"""
Nova Vault asset generator: renders the approved v2 design assets (icons,
logo, wallpaper, button glyphs, app icon) to PNG/JPG with headless Chromium,
and writes include/nova_icons.h. Run from the repository root:
    python3 tools/mkassets.py
The generated files are committed, so the PS4 build does not need Chromium.
"""
import os, sys
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG = os.path.join(ROOT, "assets", "images")

# name, svg path (24x24 viewBox), filled?
ICONS = [
    ("HOME", "M3 11l9-7 9 7M5 10v10h5v-6h4v6h5V10", 0),
    ("GAMES", "M7 8h10a5 5 0 0 1 4.6 7l-1.2 2.7a2.2 2.2 0 0 1-3.6.6L14 16h-4l-2.8 2.3a2.2 2.2 0 0 1-3.6-.6L2.4 15A5 5 0 0 1 7 8zM8 11v4M6 13h4M16 12h.01M18 14h.01", 0),
    ("CHEATS", "M5 19L15 9M15 3l.9 2.1L18 6l-2.1.9L15 9l-.9-2.1L12 6l2.1-.9zM19 13l.5 1.5L21 15l-1.5.5L19 17l-.5-1.5L17 15l1.5-.5z", 0),
    ("SAVES", "M12 3l9 5-9 5-9-5zM3 13l9 5 9-5M3 17l9 5 9-5", 0),
    ("FILES", "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z", 0),
    ("LIBRARY", "M4 19V5a1 1 0 0 1 1-1h3v16H5a1 1 0 0 1-1-1zM8 4h4v16H8zM14.2 5.2l3.9-1 3.6 14.6-3.9 1z", 0),
    ("VIDEO", "M3 6a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2zM10 9l5 3-5 3z", 0),
    ("MUSIC", "M9 18V5l11-2v13M9 18a3 3 0 1 1-6 0 3 3 0 0 1 6 0zM20 16a3 3 0 1 1-6 0 3 3 0 0 1 6 0z", 0),
    ("SHARE", "M5 12.5a10 10 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0M2 9a14.5 14.5 0 0 1 20 0M12 19.5h.01", 0),
    ("ONLINE", "M7 18a4 4 0 0 1-.6-8A6 6 0 0 1 18 9a4.5 4.5 0 0 1-.5 9M12 12v8M9 17l3 3 3-3", 0),
    ("SYSTEM", "M7 7h10v10H7zM10 3v4M14 3v4M10 17v4M14 17v4M3 10h4M3 14h4M17 10h4M17 14h4", 0),
    ("TROPHIES", "M8 4h8v5a4 4 0 0 1-8 0zM8 6H5a3 3 0 0 0 3 4M16 6h3a3 3 0 0 1-3 4M12 13v4M8 21h8", 0),
    ("SETTINGS", "M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM12 2v3M12 19v3M4.9 4.9l2.1 2.1M17 17l2.1 2.1M2 12h3M19 12h3M4.9 19.1L7 17M17 7l2.1-2.1", 0),
    ("FILE", "M6 3h8l5 5v13H6zM14 3v5h5", 0),
    ("TEXT", "M6 3h8l5 5v13H6zM14 3v5h5M9 13h6M9 17h6", 0),
    ("DRIVE", "M4 13h16v6H4zM4 13l2-7h12l2 7M8 16h.01", 0),
    ("DOWNLOAD", "M12 4v11M8 11l4 4 4-4M5 20h14", 0),
    ("UPLOAD", "M12 20V9M8 13l4-4 4 4M5 4h14", 0),
    ("PKG", "M12 3l8 4.5v9L12 21l-8-4.5v-9zM4 7.5l8 4.5 8-4.5M12 12v9", 0),
    ("ZIP", "M6 3h12v18H6zM12 3v2M12 7v2M12 11v2M10 15h4v3h-4z", 0),
    ("IMAGE", "M4 5h16v14H4zM4 16l5-5 4 4 3-3 4 4M15 9h.01", 0),
    ("PLAY", "M8 5v14l11-7z", 1),
    ("PAUSE", "M7 5h4v14H7zM13 5h4v14h-4z", 1),
    ("PREV", "M6 5h2v14H6zM20 5v14L9 12z", 1),
    ("NEXT", "M16 5h2v14h-2zM4 5v14l11-7z", 1),
    ("PLUS", "M12 5v14M5 12h14", 0),
    ("TRASH", "M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3", 0),
    ("RENAME", "M4 20l4-1 11-11-3-3L5 16zM14 6l3 3", 0),
    ("COPY", "M8 8h11v12H8zM5 16V4h11", 0),
    ("CUT", "M9 6a3 3 0 1 1-6 0 3 3 0 0 1 6 0zM9 18a3 3 0 1 1-6 0 3 3 0 0 1 6 0zM8.1 8.1L20 20M8.1 15.9L20 4", 0),
    ("PASTE", "M9 3h6v3H9zM7 5H5v16h14V5h-2", 0),
    ("INFO", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 11v6M12 7.5h.01", 0),
    ("STAR", "M12 3l2.7 5.6 6.1.9-4.4 4.3 1 6.1L12 17l-5.4 2.9 1-6.1-4.4-4.3 6.1-.9z", 0),
    ("CHECK", "M5 12.5l4.5 4.5L19 7.5", 0),
    ("THERMO", "M14 14.8V4a2 2 0 0 0-4 0v10.8a4 4 0 1 0 4 0z", 0),
    ("LOCK", "M6 11h12v10H6zM8 11V7a4 4 0 0 1 8 0v4", 0),
    ("USER", "M12 12a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM4 21a8 8 0 0 1 16 0", 0),
    ("REFRESH", "M20 11a8 8 0 1 0-2.3 5.7M20 4v7h-7", 0),
    ("SEARCH", "M11 18a7 7 0 1 0 0-14 7 7 0 0 0 0 14zM20 20l-4-4", 0),
    ("BACK", "M15 5l-7 7 7 7", 0),
    ("CHEVRON", "M9 5l7 7-7 7", 0),
    ("LINK", "M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1", 0),
    ("FAN", "M12 10a2 2 0 1 0 0 4 2 2 0 0 0 0-4zM12 10c0-4 1-7 4-7s3 4-2 7M14 12c4 0 7 1 7 4s-4 3-7-2M12 14c0 4-1 7-4 7s-3-4 2-7M10 12c-4 0-7-1-7-4s4-3 7 2", 0),
    ("POWER", "M12 3v9M6.3 6.3a8 8 0 1 0 11.4 0", 0),
    ("MONITOR", "M3 5h18v12H3zM8 21h8M12 17v4", 0),
    ("PHONE", "M7 3h10v18H7zM11 18h2", 0),
    ("SHUFFLE", "M3 7h3c3 0 5 10 9 10h5M17 14l3 3-3 3M3 17h3c1.5 0 2.7-1.5 3.7-3.3M13.3 9.3C14 8 15 7 16.5 7H20M17 4l3 3-3 3", 0),
    ("REPEAT", "M4 12V9a3 3 0 0 1 3-3h13M17 3l3 3-3 3M20 12v3a3 3 0 0 1-3 3H4M7 21l-3-3 3-3", 0),
    ("LIST", "M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01", 0),
    ("SUBS", "M3 5h18v14H3zM7 15h4M13 15h4M7 11h10", 0),
    ("VOLUME", "M4 9h4l5-4v14l-5-4H4zM16 9a4 4 0 0 1 0 6M19 6a8 8 0 0 1 0 12", 0),
    ("CLOSE", "M6 6l12 12M18 6L6 18", 0),
    ("FOLDER_PLUS", "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2zM12 10v6M9 13h6", 0),
    ("SAVE_DL", "M5 4h11l3 3v13H5zM8 4v5h7V4M12 12v6M9.5 15.5L12 18l2.5-2.5", 0),
    ("TOGGLE", "M7 7h10a5 5 0 0 1 0 10H7A5 5 0 0 1 7 7zM16 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5z", 0),
    ("HEALTH", "M12 20.5s-8-4.6-8-10.5a4.5 4.5 0 0 1 8-2.8A4.5 4.5 0 0 1 20 10c0 5.9-8 10.5-8 10.5zM6.5 12h3l1.5-2.5 2 4.5 1.5-2h3", 0),
    ("WARN", "M12 4l9 16H3zM12 10v4.5M12 17.5h.01", 0),
]

COLS = 8

def sheet_html(cell):
    rows = (len(ICONS) + COLS - 1) // COLS
    sw = 2.0 if cell <= 64 else 1.8
    items = []
    for i, (name, d, fill) in enumerate(ICONS):
        x, y = (i % COLS) * cell, (i // COLS) * cell
        pad = cell * 0.04
        attrs = 'fill="#FFFFFF" stroke="none"' if fill else 'fill="none" stroke="#FFFFFF" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round"' % sw
        items.append('<svg style="position:absolute;left:%dpx;top:%dpx" width="%d" height="%d" viewBox="%f %f %f %f"><path d="%s" %s/></svg>'
                     % (x, y, cell, cell, -pad / cell * 24, -pad / cell * 24, 24 + 2 * pad / cell * 24, 24 + 2 * pad / cell * 24, d, attrs))
    return COLS * cell, rows * cell, '<html><body style="margin:0;background:transparent">%s</body></html>' % "".join(items)

STAR = "M100 34 C105 86 114 95 166 100 C114 105 105 114 100 166 C95 114 86 105 34 100 C86 95 95 86 100 34 Z"

def logo_svg(size, rounded=True):
    rx = 46 if rounded else 0
    inset = 4 if rounded else 0
    full = 192 if rounded else 200
    return '''<svg width="%d" height="%d" viewBox="0 0 200 200">
<defs>
<linearGradient id="aBg" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#1A1F4E"/><stop offset="0.55" stop-color="#3B1D7A"/><stop offset="1" stop-color="#0A5C8C"/></linearGradient>
<radialGradient id="aGlow" cx="0.5" cy="0.5" r="0.5"><stop offset="0" stop-color="#FFFFFF" stop-opacity="0.95"/><stop offset="0.25" stop-color="#9ADFFF" stop-opacity="0.65"/><stop offset="0.6" stop-color="#7C5CFF" stop-opacity="0.25"/><stop offset="1" stop-color="#7C5CFF" stop-opacity="0"/></radialGradient>
<linearGradient id="aOrbit" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#FFFFFF" stop-opacity="0"/><stop offset="0.5" stop-color="#CFE9FF" stop-opacity="0.9"/><stop offset="1" stop-color="#FFFFFF" stop-opacity="0.1"/></linearGradient>
<linearGradient id="aGloss" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#FFFFFF" stop-opacity="0.18"/><stop offset="1" stop-color="#FFFFFF" stop-opacity="0"/></linearGradient>
</defs>
<rect x="%d" y="%d" width="%d" height="%d" rx="%d" fill="url(#aBg)"/>
<circle cx="34" cy="44" r="1.6" fill="#FFFFFF" opacity="0.7"/><circle cx="160" cy="36" r="1.2" fill="#FFFFFF" opacity="0.6"/>
<circle cx="150" cy="160" r="1.4" fill="#FFFFFF" opacity="0.5"/><circle cx="48" cy="152" r="1" fill="#FFFFFF" opacity="0.6"/>
<circle cx="100" cy="100" r="72" fill="url(#aGlow)"/>
<ellipse cx="100" cy="100" rx="80" ry="24" fill="none" stroke="url(#aOrbit)" stroke-width="3" transform="rotate(-22 100 100)"/>
<path d="%s" fill="#FFFFFF"/>
<circle cx="170" cy="72" r="5" fill="#9ADFFF"/>
<rect x="%d" y="%d" width="%d" height="96" rx="%d" fill="url(#aGloss)"/>
</svg>''' % (size, size, inset, inset, full, full, rx, STAR, inset, inset, full, rx)

WALL = '''<html><body style="margin:0"><div style="width:1920px;height:1080px;background-color:#0B0E1A;background-image:
radial-gradient(1230px 840px at 92% -10%, rgba(88,120,255,0.45), rgba(0,0,0,0)),
radial-gradient(1050px 780px at 18% 110%, rgba(170,90,230,0.35), rgba(0,0,0,0)),
radial-gradient(900px 630px at 60% 85%, rgba(20,170,190,0.18), rgba(0,0,0,0))"></div></body></html>'''

BUTTONS = {
    "footer_ico_cross": '<path d="M7.5 7.5l7 7M14.5 7.5l-7 7" stroke="#9EC1FF" stroke-width="1.8" stroke-linecap="round" fill="none"/>',
    "footer_ico_circle": '<circle cx="11" cy="11" r="4.5" fill="none" stroke="#FF8A93" stroke-width="1.8"/>',
    "footer_ico_triangle": '<path d="M11 6.5l4.5 8h-9z" fill="none" stroke="#5FE0B6" stroke-width="1.8" stroke-linejoin="round"/>',
    "footer_ico_square": '<rect x="7" y="7" width="8" height="8" fill="none" stroke="#F2A0E6" stroke-width="1.8"/>',
}

def shot(page, html, w, h, path, transparent=True, jpeg=False):
    page.set_viewport_size({"width": w, "height": h})
    page.set_content(html)
    page.wait_for_timeout(50)
    if jpeg:
        page.screenshot(path=path, type="jpeg", quality=92, clip={"x": 0, "y": 0, "width": w, "height": h})
    else:
        page.screenshot(path=path, omit_background=transparent, clip={"x": 0, "y": 0, "width": w, "height": h})

with sync_playwright() as p:
    b = p.chromium.launch()
    page = b.new_page(device_scale_factor=1)
    for cell in (64, 128):
        w, h, html = sheet_html(cell)
        shot(page, html, w, h, os.path.join(IMG, "nv_glyphs%d.png" % cell))
    body = '<html><body style="margin:0;background:transparent">%s</body></html>'
    shot(page, body % logo_svg(512), 512, 512, os.path.join(IMG, "logo.png"))
    shot(page, body % logo_svg(512, rounded=False), 512, 512, os.path.join(ROOT, "sce_sys", "icon0.png"), transparent=False)
    page2 = b.new_page(device_scale_factor=2)
    shot(page2, body % logo_svg(512, rounded=False), 512, 512, os.path.join(ROOT, "sce_sys", "icon0_4k.png"), transparent=False)
    page2.close()
    shot(page, WALL, 1920, 1080, os.path.join(IMG, "bgimg.jpg"), jpeg=True)
    for name, inner in BUTTONS.items():
        svg = '<svg width="96" height="96" viewBox="0 0 22 22"><circle cx="11" cy="11" r="10" fill="rgba(255,255,255,0.16)"/>%s</svg>' % inner
        shot(page, body % svg, 96, 96, os.path.join(IMG, name + ".png"))
    b.close()

with open(os.path.join(ROOT, "include", "nova_icons.h"), "w") as f:
    f.write("/* Generated by tools/mkassets.py - glyph sheet order */\n#ifndef NOVA_ICONS_H\n#define NOVA_ICONS_H\n\n")
    f.write("#define NVI_COLS %d\n\nenum nv_icon_id\n{\n" % COLS)
    for i, (name, _, _) in enumerate(ICONS):
        f.write("\tNVI_%s,%s\n" % (name, " /* %d */" % i))
    f.write("\tNVI_COUNT\n};\n\n#endif\n")
print("ok", len(ICONS), "icons")
