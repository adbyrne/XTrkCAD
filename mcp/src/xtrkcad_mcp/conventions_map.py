"""The conventions map: a picture of what check_conventions reads and finds.

Track is drawn from the layout file, coloured by its layer's category
(Mainline, Passing, ... from the Layer Groups, spec 3.1). Each convention
note is a marker labelled with its kind and id. Each finding with a
position gets a numbered circle coloured by severity; the list below the
map gives every finding by number, the ones without a position (Layer
Group rules, say) included.
"""

from __future__ import annotations

from pathlib import Path

from .conventions import (
    _track_polylines,
    check_conventions,
    layer_categories,
    read_convention_notes,
)
from .models import Layout
from .svg_views import _S, _XF

CATEGORY_COLORS = {
    "mainline": "#C62828",
    "passing": "#EF6C00",
    "storage": "#1565C0",
    "staging": "#6A1B9A",
    "connecting": "#2E7D32",
    "service": "#795548",
    "scenery": "#9E9E9E",
    "ignore": "#BDBDBD",
}
_CATEGORY_ORDER = tuple(CATEGORY_COLORS)
SEVERITY_COLORS = {"error": "#D50000", "warning": "#FF8F00", "info": "#2962FF"}
_NOTE_FILL = "#FFFFFF"
_NOTE_STROKE = "#212121"
_TEXT = "#212121"
_ROOM = "#9E9E9E"

_WIDTH = 1100
_PAD = 40
_LINE = 15          # list line height, px


_HALO = {"stroke": "#FFFFFF", "stroke_width": "3", "paint_order": "stroke"}
_CHAR_W = 5.6       # px per character of a 10 px label, about
_LABEL_H = 11


def _label_width(label: str) -> float:
    return _CHAR_W * len(label)


def _place_label(placed: list, x: float, y: float, label: str) -> tuple[float, float]:
    """Where a note's label goes: beside its marker, right then left,
    moved down a line at a time until it overlaps no label placed before.
    Returns the text's x and baseline y; records its box in ``placed``."""
    w = _label_width(label)
    for step in range(12):
        for lx in (x + 7, x - 7 - w):
            ly = y - 4 + step * _LABEL_H
            box = (lx, ly - _LABEL_H + 2, lx + w, ly + 2)
            if not any(box[0] < b[2] and b[0] < box[2] and box[1] < b[3] and b[1] < box[3]
                       for b in placed):
                placed.append(box)
                return lx, ly
    lx, ly = x + 7, y - 4
    placed.append((lx, ly - _LABEL_H + 2, lx + w, ly + 2))
    return lx, ly


def _note_label(kind: str, ident: str, fields: dict) -> str:
    if kind == "yard_track" and isinstance(fields.get("label"), str):
        return f"{ident} {fields['label']}"
    if kind == "house_track" and isinstance(fields.get("label"), str):
        return f"{ident} {fields['label']}"
    return f"{kind} {ident}"


def _bounds(layout: Layout, tracks, notes) -> tuple[float, float, float, float]:
    if layout.room_width > 0 and layout.room_height > 0:
        return 0.0, 0.0, layout.room_width, layout.room_height
    xs, ys = [], []
    for t in tracks:
        for line in _track_polylines(t):
            xs += [p[0] for p in line]
            ys += [p[1] for p in line]
    xs += [n.x for n in notes]
    ys += [n.y for n in notes]
    if not xs:
        return 0.0, 0.0, 12.0, 12.0
    lo_x, hi_x, lo_y, hi_y = min(xs), max(xs), min(ys), max(ys)
    return lo_x - 6, lo_y - 6, max(hi_x, lo_x + 1) + 6, max(hi_y, lo_y + 1) + 6


def build_map(layout: Layout, title: str, scope: set[int] | None = None
              ) -> tuple[_S, dict]:
    """The map's SVG and a summary of what it shows."""
    issues = check_conventions(layout)
    notes, _ = read_convention_notes(layout)
    categories = layer_categories(layout)

    def in_scope(layer) -> bool:
        return scope is None or layer is None or layer in scope

    tracks = [t for t in layout.tracks if in_scope(t.layer)]
    notes = [n for n in notes if in_scope(n.layer)]
    issues = [i for i in issues if in_scope(i.layer)]

    x0, y0, x1, y1 = _bounds(layout, tracks, notes)
    xf = _XF(x0, y0, x1, y1, _WIDTH, _PAD)
    map_h = xf.svg_h
    legend_h = 2 * _LINE + 10
    list_lines = max(1, len(issues))
    height = 30 + map_h + legend_h + list_lines * _LINE + 20
    svg = _S(_WIDTH, int(height))
    svg.rect(0, 0, _WIDTH, height, fill="#FFFFFF")
    svg.text(_PAD, 22, f"{title}: conventions map", font_family="sans-serif",
             font_size="16", font_weight="bold", fill=_TEXT)

    svg.gopen(transform="translate(0,30)")
    if layout.room_width > 0 and layout.room_height > 0:
        svg.rect(xf.x(0), xf.y(layout.room_height), xf.ln(layout.room_width),
                 xf.ln(layout.room_height), fill="none", stroke=_ROOM, stroke_width="1")

    used: set[str] = set()
    for track in tracks:
        cat = categories.get(track.layer, ("mainline", "default"))[0]
        used.add(cat)
        color = CATEGORY_COLORS.get(cat, "#000000")
        for line in _track_polylines(track):
            svg.polyline(xf.pts(line), stroke=color, stroke_width="2.5",
                         stroke_linecap="round", **{"class": "track"})

    # Labels keep clear of every marker and of each other.
    placed: list[tuple[float, float, float, float]] = [
        (xf.x(n.x) - 6, xf.y(n.y) - 6, xf.x(n.x) + 6, xf.y(n.y) + 6) for n in notes]
    for note in sorted(notes, key=lambda n: (-n.y, n.x)):
        x, y = xf.x(note.x), xf.y(note.y)
        svg.poly([(x, y - 5), (x + 5, y), (x, y + 5), (x - 5, y)], fill=_NOTE_FILL,
                 stroke=_NOTE_STROKE, stroke_width="1.2", **{"class": "note"})
        label = _note_label(note.kind, note.id, note.fields)
        lx, ly = _place_label(placed, x, y, label)
        if abs(ly - (y - 4)) > 8 or lx < x:
            # A leader line from the marker to a label moved away from it.
            svg.line(x, y, lx if lx > x else lx + _label_width(label), ly - 3,
                     stroke=_ROOM, stroke_width="0.6")
        svg.text(lx, ly, label, font_family="sans-serif", font_size="10", fill=_TEXT,
                 **_HALO)

    for number, issue in enumerate(issues, 1):
        if issue.x is None or issue.y is None:
            continue
        x, y = xf.x(issue.x), xf.y(issue.y)
        color = SEVERITY_COLORS[issue.severity]
        svg.circle(x, y, 9.0, fill="none", stroke=color, stroke_width="2",
                   **{"class": f"finding {issue.severity}"})
        svg.text(x - 16, y - 8, str(number), font_family="sans-serif", font_size="11",
                 font_weight="bold", fill=color, **_HALO)
    svg.gclose()

    # Legend: categories drawn, then the note and finding markers.
    y = 30 + map_h + 4
    x = _PAD
    for cat in _CATEGORY_ORDER:
        if cat not in used:
            continue
        svg.line(x, y, x + 22, y, stroke=CATEGORY_COLORS[cat], stroke_width="3")
        svg.text(x + 26, y + 4, cat.capitalize(), font_family="sans-serif", font_size="11",
                 fill=_TEXT)
        x += 26 + 8 * len(cat) + 22
    y += _LINE + 2
    x = _PAD
    svg.poly([(x + 6, y - 5), (x + 11, y), (x + 6, y + 5), (x + 1, y)], fill=_NOTE_FILL,
             stroke=_NOTE_STROKE, stroke_width="1.2")
    svg.text(x + 16, y + 4, "note", font_family="sans-serif", font_size="11", fill=_TEXT)
    x += 60
    for sev, color in SEVERITY_COLORS.items():
        svg.circle(x + 6, y, 6.0, fill="none", stroke=color, stroke_width="2")
        svg.text(x + 16, y + 4, sev, font_family="sans-serif", font_size="11", fill=_TEXT)
        x += 80

    # Every finding, numbered as on the map.
    y += _LINE + 6
    if not issues:
        svg.text(_PAD, y, "No findings: the layout follows the conventions.",
                 font_family="sans-serif", font_size="12", fill=_TEXT)
    for number, issue in enumerate(issues, 1):
        where = "" if issue.x is not None else "  (no position)"
        svg.text(_PAD, y, f"{number}. {issue.severity} {issue.rule}: {issue.message}{where}",
                 font_family="sans-serif", font_size="11",
                 fill=SEVERITY_COLORS[issue.severity])
        y += _LINE

    counts = {sev: sum(1 for i in issues if i.severity == sev)
              for sev in ("error", "warning", "info")}
    return svg, {
        "notes": len(notes),
        "counts": counts,
        "findings_marked": sum(1 for i in issues if i.x is not None and i.y is not None),
        "categories": sorted(used, key=lambda c: (_CATEGORY_ORDER + (c,)).index(c)),
    }


def write_map(layout: Layout, title: str, out: Path, scope: set[int] | None = None) -> dict:
    svg, summary = build_map(layout, title, scope)
    svg.save(out)
    return {"output_path": str(out), **summary}
