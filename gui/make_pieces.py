#!/usr/bin/env python3
"""Generates the OmniScient piece set (original artwork, GPL-3.0 like the rest of the project).

The flat silhouettes with a shaded right half follow the look of modern online boards while
being drawn from scratch, so the repository ships no third-party piece graphics.
"""
import os

BASE = '<rect x="24" y="80" width="52" height="11" rx="4"/>'
SHAPES = {
    "P": ['<path d="M34 80C36 66 45 62 45 49H55C55 62 64 66 66 80Z"/>', '<rect x="36" y="44" width="28" height="7" rx="3.5"/>',
          '<circle cx="50" cy="33" r="13"/>', '<rect x="28" y="79" width="44" height="11" rx="4"/>'],
    "R": ['<path d="M33 80L36 42H64L67 80Z"/>', '<path d="M27 19H37V26H45V19H55V26H63V19H73V36L66 43H34L27 36Z"/>', BASE],
    "N": ['<path d="M31 81C31 66 47 61 48 47C41 53 36 54 32 60C28 65 17 62 17 54C17 46 27 39 30 29C31 25 34 23 36 21L37 11L47 19C67 19 78 40 75 81Z"/>', BASE],
    "B": ['<path d="M35 80C37 72 43 70 43 63H57C57 70 63 72 65 80Z"/>',
          '<path d="M50 20C38 29 32 38 32 47C32 56 38 62 43 64H57C62 62 68 56 68 47C68 38 62 29 50 20Z"/>',
          '<rect x="36" y="60" width="28" height="7" rx="3.5"/>', '<circle cx="50" cy="15" r="6"/>', BASE],
    "Q": ['<path d="M29 80L17 36L33 54L34 27L45 51L50 23L55 51L66 27L67 54L83 36L71 80Z"/>',
          '<circle cx="16" cy="32" r="5.5"/>', '<circle cx="33" cy="22" r="5.5"/>', '<circle cx="50" cy="18" r="5.5"/>',
          '<circle cx="67" cy="22" r="5.5"/>', '<circle cx="84" cy="32" r="5.5"/>', BASE],
    "K": ['<path d="M46 8H54V15H61V23H54V33H46V23H39V15H46Z"/>',
          '<path d="M50 34C55 28 82 27 83 46C84 60 72 66 70 80H30C28 66 16 60 17 46C18 27 45 28 50 34Z"/>', BASE],
}
# Interior details drawn on top of the shaded body.
DETAIL = {
    "N": '<circle cx="39" cy="33" r="3.2" fill="{ink}"/><path d="M22 55L26 53" />',
    "B": '<path d="M50 33V51M42 42H58" />',
    "K": '<path d="M50 36V70M28 47C30 58 38 62 38 72M72 47C70 58 62 62 62 72" />',
    "Q": '<path d="M33 72C44 68 56 68 67 72" />',
    "R": '<path d="M36 43H64" />',
    "P": "",
}
COLORS = {"w": ("#f8f6f0", "#d9d3c4", "#39332a"), "b": ("#56524e", "#3f3b38", "#1c1917")}

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "static", "pieces")
for c, (fill, shade, ink) in COLORS.items():
    for p, shapes in SHAPES.items():
        body = "".join(shapes)
        detail = DETAIL[p].format(ink=ink)
        svg = (
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100"><defs><clipPath id="c">{body}</clipPath></defs>'
            f'<g fill="{fill}" stroke="{ink}" stroke-width="5" stroke-linejoin="round">{body}</g>'
            f'<g fill="{fill}">{body}</g>'
            f'<path clip-path="url(#c)" fill="{shade}" d="M56 0H100V100H40C58 78 60 50 56 0Z"/>'
            f'<g fill="none" stroke="{ink}" stroke-width="2.6" stroke-linecap="round">{detail}</g></svg>\n'
        )
        with open(os.path.join(out, c + p + ".svg"), "w") as f:
            f.write(svg)
