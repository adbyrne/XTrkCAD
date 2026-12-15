"""Writing convention notes (JSON Notes) into a layout file.

A note is written as XTrkCAD writes it (trknote.c WriteNote()):

    NOTE <id> <layer> 0 0 <x> <y> 0 3 "<json, escaped>"

with the text escaped by ConvertToEscapedText(): newline, tab and backslash
as \\n, \\t, \\\\, and a quote doubled. A note that goes on a track is placed
on that track, on the track's own layer, so it can't land beside its track
or on another layer (the two commonest check findings).

Every write is checked first with the convention check's own reader and
rules: a note that breaks a rule of its own (a bad field, an id already
used, a station off the main...) is refused and the file left alone. Rules
that depend on other notes, such as a reference to a station not written
yet, are reported as findings but don't stop the write, so notes can go in
in any order.
"""

from __future__ import annotations

import json
import math
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

from .conventions import (
    _UNPOSITIONED_KINDS,
    KINDS,
    ConventionNote,
    Issue,
    _track_polylines,
    check_conventions,
    snap_note,
)
from .models import Layout, TrackObject
from .parser import parse_text, unescape_text  # noqa: F401  (unescape_text re-exported)

# The file versions whose NOTE records carry a JSON Note (op 3) inline.
MIN_VERSION = 13
# jsonnoteui.c JSONNOTE_MAXTEXTLENGTH (STR_HUGE_SIZE - 1024): the escaped text
# must stay below it, or reading the file back risks a crash.
MAX_ESCAPED_LENGTH = 10240 - 1024

_NOTE_OP_JSON = 3

# Rules whose finding depends on other notes or on the whole line: a note
# written before the note it refers to is fine for now.
_DEFERRED_RULE_PREFIXES = (
    "REF_UNKNOWN_", "TERMINUS_UNKNOWN_", "TERMINUS_NO_START", "MP_",
    "SUBDIVISION_NO_RAILROAD", "GROUP_UNKNOWN",
)


def escape_text(text: str) -> str:
    """ConvertToEscapedText(): the text as it goes between the quotes."""
    out = []
    for c in text:
        if c == "\n":
            out.append("\\n")
        elif c == "\t":
            out.append("\\t")
        elif c == "\\":
            out.append("\\\\")
        elif c == '"':
            out.append('""')
        else:
            out.append(c)
    return "".join(out)


def note_line(note_id: int, layer: int, x: float, y: float, text: str) -> str:
    """The NOTE record for a JSON Note."""
    return (f"NOTE {note_id} {layer} 0 0 {x:.6f} {y:.6f} 0 {_NOTE_OP_JSON} "
            f'"{escape_text(text)}"')


def note_json(note: dict) -> str:
    """A note's JSON as the tools write it: one line, non-ASCII kept."""
    return json.dumps(note, ensure_ascii=False)


def point_on_track(track: TrackObject, at: tuple[float, float] | None = None
                   ) -> tuple[float, float]:
    """``at`` moved onto the track, or without ``at`` the middle of the
    track (of a turnout's first route)."""
    lines = [ln for ln in _track_polylines(track) if len(ln) >= 2]
    if not lines:
        if not track.endpoints:
            raise ValueError(f"Track {track.id} has no position")
        return track.endpoints[0].x, track.endpoints[0].y
    if at is None:
        line = lines[0]
        lengths = [math.dist(a, b) for a, b in zip(line, line[1:])]
        half = sum(lengths) / 2.0
        for (a, b), length in zip(zip(line, line[1:]), lengths):
            if half <= length and length > 0:
                t = half / length
                return a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])
            half -= length
        return line[-1]
    best, best_d = None, math.inf
    px, py = at
    for line in lines:
        for (x0, y0), (x1, y1) in zip(line, line[1:]):
            dx, dy = x1 - x0, y1 - y0
            seg_sq = dx * dx + dy * dy
            t = 0.0 if seg_sq < 1e-12 else max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy)
                                                        / seg_sq))
            q = (x0 + t * dx, y0 + t * dy)
            d = math.dist(q, at)
            if d < best_d:
                best, best_d = q, d
    return best


_OBJECT_KEYWORDS = ("STRAIGHT", "CURVE", "JOINT", "TURNOUT", "TURNTABLE", "BEZIER",
                    "CORNU", "DRAW", "NOTE", "TEXT", "BLOCK", "SWITCHMOTOR", "SIGNAL",
                    "CONTROL", "SENSOR", "STRUCTURE", "CAR", "HANDLAID", "BZRLIN")


def next_object_id(lines: list[str]) -> int:
    """One past the highest object index: notes share it with tracks."""
    best = 0
    for line in lines:
        parts = line.split(None, 2)
        if len(parts) >= 2 and parts[0] in _OBJECT_KEYWORDS and parts[1].isdigit():
            best = max(best, int(parts[1]))
    return best + 1


def find_note_line(lines: list[str], note_id: int) -> int | None:
    prefix = f"NOTE {note_id} "
    return next((i for i, ln in enumerate(lines) if ln.startswith(prefix)), None)


@dataclass
class NoteEdit:
    """The result of a write, update or removal."""
    written: bool = False
    errors: list[str] = field(default_factory=list)
    findings: list[dict] = field(default_factory=list)
    note_id: int | None = None
    line: str = ""
    lines: list[str] = field(default_factory=list)

    def refused(self, *errors: str) -> NoteEdit:
        self.errors.extend(errors)
        return self


def read_layout_lines(path: Path) -> tuple[list[str], Layout | None, str]:
    """The file's lines and layout, or an error for a file the tools can't
    write a JSON Note into."""
    if path.suffix.lower() == ".xtce":
        return [], None, (f"{path.name}: a .xtce archive can't be edited by the tools; "
                          "save it as .xtc in XTrkCAD first.")
    if not path.exists():
        return [], None, f"No file {path}"
    text = path.read_text(encoding="utf-8", errors="replace")
    layout = parse_text(text)
    if not layout.param_version or layout.param_version < MIN_VERSION:
        return [], None, (f"{path.name}: file version {layout.param_version or 'unknown'} "
                          f"is older than {MIN_VERSION}, which JSON Notes need: "
                          "save it in XTrkCAD 5.4 first.")
    return text.splitlines(), layout, ""


def parse_note(note) -> tuple[dict | None, str]:
    """The note as a dict, from a dict or JSON text."""
    if isinstance(note, str):
        try:
            note = json.loads(note)
        except json.JSONDecodeError as exc:
            return None, f"NOTE_INVALID_JSON: {exc}"
    if not isinstance(note, dict):
        return None, "The note must be a JSON object, such as {\"kind\": \"station\", \"id\": \"AL\"}."
    return note, ""


def own_errors(note: dict) -> list[str]:
    """Problems that make the note unusable whatever the layout holds."""
    kind = note.get("kind")
    if kind not in KINDS:
        return [f"NOTE_UNKNOWN_KIND: unknown kind {kind!r}; kinds: {', '.join(KINDS)}"]
    ident = note.get("id")
    if not isinstance(ident, str) or not ident.strip():
        return [f"NOTE_MISSING_ID: {kind} note without an id (a non-empty string)"]
    escaped = len(escape_text(note_json(note)))
    if escaped >= MAX_ESCAPED_LENGTH:
        return [(f"The note is too long ({escaped} characters as saved, the limit is "
                 f"{MAX_ESCAPED_LENGTH - 1}): split it across several notes.")]
    return []


def _issue_key(issue: Issue) -> tuple:
    return (issue.severity, issue.rule, issue.message, issue.note_id)


def check_edit(before: Layout, after_lines: list[str], note_id: int | None,
               result: NoteEdit) -> NoteEdit:
    """Run the check on the edited file and sort what it finds into
    refusals (new errors of the note's own) and findings (everything new)."""
    old = Counter(_issue_key(i) for i in check_conventions(before))
    new_issues = []
    for issue in check_conventions(parse_text("\n".join(after_lines) + "\n")):
        key = _issue_key(issue)
        if old[key]:
            old[key] -= 1
            continue
        new_issues.append(issue)
    for issue in new_issues:
        if (note_id is not None and issue.note_id == note_id and issue.severity == "error"
                and not issue.rule.startswith(_DEFERRED_RULE_PREFIXES)):
            result.errors.append(f"{issue.rule}: {issue.message}"
                                 + (f" ({issue.hint})" if issue.hint else ""))
    result.findings = [i.as_dict() for i in new_issues]
    result.lines = after_lines
    return result


def track_by_id(layout: Layout, track_id: int) -> TrackObject | None:
    return next((t for t in layout.tracks if t.id == track_id), None)


def resolve_layer(layout: Layout, layer) -> tuple[int | None, str]:
    """A layer given by index or name."""
    if layer is None:
        return 0, ""
    if isinstance(layer, int) or (isinstance(layer, str) and layer.isdigit()):
        idx = int(layer)
        if idx in layout.layers or not layout.layers:
            return idx, ""
        return None, f"No layer {idx}"
    for idx, info in layout.layers.items():
        if info.name == layer:
            return idx, ""
    return None, f"No layer named {layer!r}"


def place(layout: Layout, kind: str, track_id, at, layer
          ) -> tuple[tuple[int, float, float] | None, str]:
    """Where a note goes: (layer, x, y)."""
    if track_id is not None:
        track = track_by_id(layout, int(track_id))
        if track is None:
            return None, f"No track {track_id} in the layout"
        x, y = point_on_track(track, tuple(at) if at is not None else None)
        return (track.layer, x, y), ""
    if kind not in _UNPOSITIONED_KINDS:
        return None, (f"A {kind} note goes on its track: give a track_id "
                      "(get_track_objects lists them).")
    idx, err = resolve_layer(layout, layer)
    if err:
        return None, err
    x, y = (float(at[0]), float(at[1])) if at is not None else (0.0, 0.0)
    return (idx, x, y), ""


def write_note(path: Path, note, track_id=None, at=None, layer=None,
               lines: list[str] | None = None) -> NoteEdit:
    """Add a JSON Note; returns the edit, not yet saved. With ``lines``,
    the note is added to those (an earlier edit's result) instead of the
    file's."""
    result = NoteEdit()
    if lines is None:
        lines, layout, err = read_layout_lines(path)
        if err:
            return result.refused(err)
    else:
        layout = parse_text("\n".join(lines) + "\n")
    note, err = parse_note(note)
    if err:
        return result.refused(err)
    errors = own_errors(note)
    if errors:
        return result.refused(*errors)
    where, err = place(layout, note["kind"], track_id, at, layer)
    if err:
        return result.refused(err)
    result.note_id = next_object_id(lines)
    result.line = note_line(result.note_id, *where, note_json(note))
    return check_edit(layout, lines + [result.line], result.note_id, result)


def _read_json_note(lines: list[str], layout: Layout, note_id: int
                    ) -> tuple[int | None, dict | None, str]:
    at = find_note_line(lines, note_id)
    raw = next((n for n in layout.notes if n.id == note_id), None)
    if at is None or raw is None:
        return None, None, f"No note {note_id} in the layout"
    try:
        obj = json.loads(raw.text) if raw.op == _NOTE_OP_JSON else None
    except json.JSONDecodeError:
        obj = None
    if not isinstance(obj, dict) or obj.get("kind") not in KINDS:
        return None, None, (f"Note {note_id} is not a convention note (a JSON Note with "
                            "a known kind): the tools leave it alone.")
    return at, obj, ""


def update_note(path: Path, note_id: int, changes: dict, track_id=None, at=None,
                layer=None) -> NoteEdit:
    """Change a JSON Note's fields (a None value removes the field), and
    move it when track_id or at is given."""
    result = NoteEdit(note_id=note_id)
    lines, layout, err = read_layout_lines(path)
    if err:
        return result.refused(err)
    index, obj, err = _read_json_note(lines, layout, note_id)
    if err:
        return result.refused(err)
    if not isinstance(changes, dict):
        return result.refused("changes must be a JSON object of field: value")
    for key, value in changes.items():
        if value is None:
            obj.pop(key, None)
        else:
            obj[key] = value
    errors = own_errors(obj)
    if errors:
        return result.refused(*errors)
    raw = next(n for n in layout.notes if n.id == note_id)
    if track_id is not None or at is not None or layer is not None:
        if track_id is None and at is not None and obj["kind"] not in _UNPOSITIONED_KINDS:
            # Move along the note's own track: the one it snaps to now.
            track, _ = snap_note(layout, ConventionNote(raw.id, raw.layer, raw.x, raw.y,
                                                        obj["kind"], obj["id"]))
            track_id = track.id if track else None
        where, err = place(layout, obj["kind"], track_id, at,
                           raw.layer if layer is None else layer)
        if err:
            return result.refused(err)
    else:
        where = (raw.layer, raw.x, raw.y)
    result.line = note_line(note_id, *where, note_json(obj))
    after = lines[:index] + [result.line] + lines[index + 1:]
    return check_edit(layout, after, note_id, result)


def remove_note(path: Path, note_id: int) -> tuple[NoteEdit, dict | None]:
    """Remove a JSON Note; returns the edit and the removed note's JSON."""
    result = NoteEdit(note_id=note_id)
    lines, layout, err = read_layout_lines(path)
    if err:
        return result.refused(err), None
    index, obj, err = _read_json_note(lines, layout, note_id)
    if err:
        return result.refused(err), None
    after = lines[:index] + lines[index + 1:]
    check_edit(layout, after, None, result)
    return result, obj
