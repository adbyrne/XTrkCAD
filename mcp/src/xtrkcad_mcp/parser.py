"""Parser for XTrkCAD .xtc / .xtce layout files."""

import io
import re
from collections.abc import Iterable
from pathlib import Path

from xtrkcad_mcp.models import (
    Endpoint,
    LayerGroup,
    LayerInfo,
    Layout,
    NoteObject,
    TrackObject,
)

TRACK_KINDS = frozenset(
    {"STRAIGHT", "CURVE", "JOINT", "TURNOUT", "TURNTABLE", "CORNU", "BEZIER", "HANDLAID"}
)
# A turnout's segment lines, numbered from 1 in the order they come; a P
# line's route names them by number. Not T/E (endpoints), D (offset), P, X.
# trkseg.c ReadSegs(): a letter, then an optional format version digit.
_TURNOUT_SEGMENT_TAGS = frozenset(["S", "C", "W", "L", "A", "H", "J", "G", "Y", "F", "Z", "B", "M", "Q"])

# paramVersion >= this value means NOTE content is inline (not multiline until END).
_VERSION_INLINENOTE = 12

# paramVersion >= this value can carry LAYERGROUP records; XTrkCAD ignores
# them in older files, and so does this parser.
_VERSION_LAYERGROUPS = 13


def _parse_roomsize(value: str) -> tuple[float, float]:
    parts = value.split("x")
    if len(parts) == 2:
        try:
            return float(parts[0].strip()), float(parts[1].strip())
        except ValueError:
            pass
    return 0.0, 0.0


def _parse_layers_line(line: str, layout: Layout) -> None:
    """Parse a LAYERS record and store in layout.layers."""
    # LAYERS index visible flag visible_color ... "Name"
    # LAYERS CURRENT index
    parts = line.split(None, 3)
    if len(parts) < 2:
        return
    if parts[1] == "CURRENT":
        return
    try:
        idx = int(parts[1])
    except ValueError:
        return
    # Extract quoted name at end of line
    q = line.rfind('"')
    qstart = line.rfind('"', 0, q)
    name = line[qstart + 1:q] if q > 0 and qstart >= 0 else f"Layer {idx}"
    # Visibility is the 3rd token (index 2)
    visible = True
    if len(parts) >= 3:
        try:
            visible = int(parts[2]) != 0
        except ValueError:
            pass
    layout.layers[idx] = LayerInfo(index=idx, name=name, visible=visible)


def _parse_layergroup_line(line: str, layout: Layout) -> None:
    """Parse a LAYERGROUP DEFINE or MEMBERS record into layout.layer_groups.

    LAYERGROUP DEFINE <idx> "<name>"
    LAYERGROUP MEMBERS <idx> "<n>;<n>;..."   (n = layer index + 1)

    Follows XTrkCAD's ReadLayerGroups(): a DEFINE is accepted only for the
    next index in sequence, and member values below 1 are skipped.
    """
    parts = line.split(None, 3)
    if len(parts) < 4:
        return
    try:
        idx = int(parts[2])
    except ValueError:
        return
    value = _first_quoted(line)
    if parts[1] == "DEFINE":
        if idx == len(layout.layer_groups):
            layout.layer_groups.append(LayerGroup(index=idx, name=value))
    elif parts[1] == "MEMBERS":
        if not 0 <= idx < len(layout.layer_groups):
            return
        members: list[int] = []
        for token in value.replace(",", ";").replace(" ", ";").split(";"):
            try:
                n = int(token)
            except ValueError:
                continue
            if n > 0 and n - 1 not in members:
                members.append(n - 1)
        layout.layer_groups[idx].layers = members


def _scan_quoted(line: str, start: int) -> tuple[str, int] | None:
    """Scan a double-quoted field starting at line[start] == '"'.

    A doubled quote ("") inside the field is an escaped literal quote, not a
    terminator -- matches the native app's ConvertToEscapedText convention
    (CSV-style quote doubling), needed to read JSON Note bodies correctly
    since they're full of embedded '"' characters. Returns (unescaped
    content, index just after the closing quote), or None if unterminated.
    """
    i = start + 1
    out = []
    n = len(line)
    while i < n:
        if line[i] == '"':
            if i + 1 < n and line[i + 1] == '"':
                out.append('"')
                i += 2
                continue
            return "".join(out), i + 1
        out.append(line[i])
        i += 1
    return None


def _first_quoted(line: str) -> str:
    """Return the content of the first double-quoted string in line, or ''."""
    q1 = line.find('"')
    if q1 < 0:
        return ""
    result = _scan_quoted(line, q1)
    return result[0] if result else ""


def _two_quoted(line: str) -> tuple[str, str]:
    """Return the contents of the first two double-quoted strings in line."""
    q1 = line.find('"')
    if q1 < 0:
        return "", ""
    first_result = _scan_quoted(line, q1)
    if first_result is None:
        return "", ""
    first, after = first_result
    q2 = line.find('"', after)
    if q2 < 0:
        return first, ""
    second_result = _scan_quoted(line, q2)
    second = second_result[0] if second_result else ""
    return first, second


def unescape_text(text: str) -> str:
    """Undo the escapes XTrkCAD writes in a quoted field: \\n, \\t and \\\\
    (ConvertFromEscapedText(), which GetArgs() applies to every quoted
    field). The doubled quotes are undone by _scan_quoted(). Like the app,
    any other character after a backslash is dropped with it, and so is a
    backslash at the end."""
    if "\\" not in text:
        return text
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "\\":
            nxt = text[i + 1] if i + 1 < n else ""
            if nxt == "n":
                out.append("\n")
            elif nxt == "t":
                out.append("\t")
            elif nxt == "\\":
                out.append("\\")
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def parse_file(path: str | Path) -> Layout:
    """Parse an XTrkCAD layout file and return a Layout object."""
    with Path(path).open(encoding="utf-8", errors="replace") as fh:
        return parse_lines(fh)


def parse_text(text: str) -> Layout:
    """Parse the text of a layout file."""
    return parse_lines(io.StringIO(text))


def parse_lines(lines: Iterable[str]) -> Layout:
    """Parse a layout file's lines (each may end with a newline)."""
    layout = Layout()
    current_track: TrackObject | None = None
    in_subsegs = False   # inside a turnout's SUBSEGS ... SUBSEND block
    current_note: NoteObject | None = None
    note_text_lines: list[str] = []

    for raw_line in lines:
        line = raw_line.rstrip("\n")

        # END terminates both tracks and old-format (pre-v12) multiline notes.
        if line.strip() == "END":
            if current_note is not None:
                current_note.text = "\n".join(note_text_lines).strip()
                layout.notes.append(current_note)
                current_note = None
                note_text_lines = []
            else:
                current_track = None
            continue

        # Accumulate old-format multiline note body (any line before END).
        if current_note is not None:
            note_text_lines.append(line)
            continue

        if line.startswith("\t"):
            if current_track is None:
                continue
            parts = line.strip().split()
            if not parts:
                continue
            tag = parts[0]
            if tag in ("T", "T4") and len(parts) >= 5:
                try:
                    connected_id = int(parts[1])
                    x, y, angle = float(parts[2]), float(parts[3]), float(parts[4])
                    current_track.endpoints.append(
                        Endpoint(x=x, y=y, angle=angle, connected_to=connected_id)
                    )
                except (ValueError, IndexError):
                    pass
            elif current_track.kind == "TURNOUT" and tag == "P":
                # P "name" seg seg 0 seg ...: a route through the turnout's
                # segments (1-based; 0 separates its parts).
                m = re.match(r'P\s+"([^"]*)"\s*(.*)', line.strip())
                if m:
                    try:
                        segs = [int(v) for v in m.group(2).split()]
                    except ValueError:
                        segs = []
                    current_track.extra.setdefault("paths", []).append((m.group(1), segs))
                continue
            elif current_track.kind == "TURNOUT" and tag in ("SUBSEGS", "SUBSEND"):
                in_subsegs = tag == "SUBSEGS"
                continue
            elif (current_track.kind == "TURNOUT" and tag[0] in _TURNOUT_SEGMENT_TAGS
                  and (len(tag) == 1 or tag[1:].isdigit())):
                if in_subsegs:
                    continue
                try:
                    values = [float(v) for v in parts[1:]]
                except ValueError:
                    values = []
                version = int(tag[1:]) if len(tag) > 1 else 0
                current_track.extra.setdefault("segments", []).append((tag[0], version, values))
                continue
            elif tag in ("E", "E4") and len(parts) >= 4:
                try:
                    x, y, angle = float(parts[1]), float(parts[2]), float(parts[3])
                    current_track.endpoints.append(
                        Endpoint(x=x, y=y, angle=angle, connected_to=None)
                    )
                except (ValueError, IndexError):
                    pass
            continue

        parts = line.split()
        if not parts or line.startswith("#"):
            continue

        keyword = parts[0]

        if keyword == "VERSION" and len(parts) >= 2:
            try:
                layout.param_version = int(parts[1])
            except ValueError:
                pass
            if len(parts) >= 3:
                layout.version = parts[2]
        elif keyword == "TITLE1":
            layout.title1 = line[len("TITLE1 "):]
        elif keyword == "TITLE2":
            layout.title2 = line[len("TITLE2 "):]
        elif keyword == "SCALE" and len(parts) >= 2:
            layout.scale = parts[1]
        elif keyword == "ROOMSIZE" and len(parts) >= 3:
            layout.room_width, layout.room_height = _parse_roomsize(
                line[len("ROOMSIZE "):]
            )
        elif keyword == "LAYERS":
            _parse_layers_line(line, layout)
        elif (keyword == "LAYERGROUP"
              and layout.param_version >= _VERSION_LAYERGROUPS):
            _parse_layergroup_line(line, layout)
        elif keyword == "NOTE" and not line.startswith("NOTE MAIN") and len(parts) >= 9:
            # NOTE id layer 0 0 x y 0 op_or_len [content...]
            try:
                note_id = int(parts[1])
                note_layer = int(parts[2])
                note_x = float(parts[5])
                note_y = float(parts[6])
                field8 = int(parts[8])
            except (ValueError, IndexError):
                continue
            if layout.param_version >= _VERSION_INLINENOTE:
                # Inline format: field8 = op; content is the first quoted string.
                op = field8
                if op == 0 or op == 3:
                    text = unescape_text(_first_quoted(line))
                    title = ""
                else:
                    text, title = (unescape_text(t) for t in _two_quoted(line))
                layout.notes.append(NoteObject(
                    id=note_id, layer=note_layer,
                    x=note_x, y=note_y,
                    op=op, text=text, title=title,
                ))
            else:
                # Multiline format: field8 = byte count; text on following lines.
                current_note = NoteObject(
                    id=note_id, layer=note_layer,
                    x=note_x, y=note_y,
                    op=0, text="",
                )
                note_text_lines = []
        elif keyword in TRACK_KINDS and len(parts) >= 2:
            try:
                track_id = int(parts[1])
            except ValueError:
                continue
            layer = 0
            if len(parts) >= 3:
                try:
                    layer = int(parts[2])
                except ValueError:
                    pass
            extra: dict = {}
            if keyword == "CURVE":
                # Format: CURVE id layer options 0 0 scale bits cx cy 0 radius ...
                # Indices:   0    1   2      3   4 5  6    7   8  9 10  11
                if len(parts) >= 12:
                    try:
                        extra["cx"] = float(parts[8])
                        extra["cy"] = float(parts[9])
                        extra["radius"] = float(parts[11])
                    except (ValueError, IndexError):
                        pass
            elif keyword == "TURNTABLE":
                # Same field layout as CURVE: cx=parts[8], cy=parts[9], radius=parts[11]
                if len(parts) >= 12:
                    try:
                        extra["cx"] = float(parts[8])
                        extra["cy"] = float(parts[9])
                        extra["radius"] = float(parts[11])
                    except (ValueError, IndexError):
                        pass
            elif keyword == "TURNOUT":
                q = line.find('"')
                if q >= 0:
                    extra["name"] = line[q:].strip('"')
                # TURNOUT id layer options 0 0 scale bits ox oy 0 angle "name"
                try:
                    extra["origin"] = (float(parts[8]), float(parts[9]))
                    extra["angle"] = float(parts[11])
                except (ValueError, IndexError):
                    pass
            current_track = TrackObject(
                id=track_id, kind=keyword, layer=layer, extra=extra
            )
            in_subsegs = False
            layout.tracks.append(current_track)

    return layout
