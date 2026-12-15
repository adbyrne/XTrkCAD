"""apply_conventions: upgrade a layout's notes to the conventions v1.

- Text-prefix notes (conventions v0) become JSON Notes, in place: same note,
  same layer and position, the text replaced by its JSON:

      STATION: <id> [!TERM] [!SWB] [@ref]   -> station (terminus, ref_tag)
      INDUSTRY: <id> [name...] [@station]   -> industry (name, station)
      STORAGE: <id> [name...]               -> storage (name)
      REFERENCE: <id> [mp_scale=N]          -> reference (mp_scale); MP_ZERO
                                               becomes the MP 0 anchor
      YARD_TRACK: <id> <label...>           -> yard_track (label)
      HOUSE_TRACK: <id> [label...]          -> house_track (label)

  Prefixes match in any case (``Yard_TRACK:``).
- A switchback flag (``!SWB``, or ``"switchback": true`` on a JSON station)
  becomes a ``switchback`` note on the tail track: the off-main track that
  leaves a main turnout through its points, nearest the station (spec 4.9).
  One candidate is placed; several, or none, are left for the user.
- A ``STORAGE:`` note that looks like a railroad facility (on service
  track, or named like one) is left for the user: a ``facility`` needs a
  type only the user knows (spec 4.8).

Nothing is decided silently: every change, every note left alone and why,
is in the result.
"""

from __future__ import annotations

import json
import math
import re
from dataclasses import dataclass, field

from .conventions import (
    FACILITY_TYPES,
    ConventionNote,
    _main_layers,
    layer_categories,
    snap_note,
)
from .models import Layout, NoteObject, TrackObject
from .note_writer import note_json, note_line, point_on_track

_NOTE_OP_TEXT = 0
_NOTE_OP_JSON = 3

# v0 MP_ZERO's default scale (stations.py _extract_mp_scale): 12 in per MP.
_V0_MP_SCALE = 12.0
# How far (layout inches) a switchback's switch may be from its station.
SWITCHBACK_REACH = 48.0

# Words that make a STORAGE: note look like a facility, and the type they hint.
_FACILITY_WORDS = {
    "coal": "coal", "ice": "ice", "water": "water", "tank": "water", "sand": "sand",
    "ash": "ash", "ashpit": "ash", "turntable": "turntable", "fuel": "fuel",
    "diesel": "fuel", "oil": "fuel", "scale": "scale", "rip": "car_repair",
    "repair": "car_repair", "engine": "engine_service", "enginehouse": "engine_service",
    "roundhouse": "engine_service",
}


@dataclass
class Plan:
    """What apply_conventions would do."""
    changes: list[dict] = field(default_factory=list)      # notes rewritten
    added: list[dict] = field(default_factory=list)        # notes added
    for_user: list[dict] = field(default_factory=list)     # left alone, and why
    replace: dict[int, str] = field(default_factory=dict)  # note id -> new line
    new_notes: list[tuple[int, float, float, dict]] = field(default_factory=list)


def _tokens(text: str, prefix: str) -> list[str]:
    return text.strip()[len(prefix):].split()


def _split_at(tokens: list[str]) -> tuple[list[str], str | None]:
    """Tokens without the @ref one, and the ref."""
    ref = None
    rest = []
    for tok in tokens:
        if tok.startswith("@") and len(tok) > 1:
            ref = tok[1:]
        else:
            rest.append(tok)
    return rest, ref


def convert_text(text: str) -> tuple[dict | None, list[str], bool]:
    """A v0 text note as v1 JSON: (note, remarks, switchback flag), or
    (None, [why], False) when it isn't one or can't be converted."""
    stripped = text.strip()
    upper = stripped.upper()
    for prefix in ("STATION:", "INDUSTRY:", "STORAGE:", "REFERENCE:", "YARD_TRACK:",
                   "HOUSE_TRACK:"):
        if upper.startswith(prefix):
            break
    else:
        return None, [], False
    tokens = _tokens(stripped, prefix)
    if not tokens:
        return None, [f"{prefix} note without an id"], False
    kind = prefix[:-1].lower()
    ident, rest = tokens[0], tokens[1:]
    note: dict = {"kind": kind, "id": ident}
    remarks: list[str] = []
    switchback = False
    if kind == "station":
        rest, ref = _split_at(rest)
        ignored = []
        for tok in rest:
            if tok == "!TERM":
                note["terminus"] = True
            elif tok == "!SWB":
                switchback = True
            else:
                ignored.append(tok)
        if ref:
            note["ref_tag"] = ref
        if ignored:
            remarks.append(f"ignored {' '.join(ignored)!r} (not read by v0 either)")
    elif kind == "industry":
        rest, ref = _split_at(rest)
        if rest:
            note["name"] = " ".join(rest)
        if ref:
            note["station"] = ref
    elif kind == "storage":
        if rest:
            note["name"] = " ".join(rest)
    elif kind == "reference":
        ignored = []
        for tok in rest:
            m = re.fullmatch(r"mp_scale=([0-9.]+)", tok)
            if m:
                note["mp_scale"] = float(m.group(1))
            else:
                ignored.append(tok)
        if ident == "MP_ZERO":
            note["mp"] = 0
            if "mp_scale" not in note:
                note["mp_scale"] = _V0_MP_SCALE
                remarks.append("mp_scale 12 (the v0 default)")
            note["mp_unit"] = "in"
            remarks.append("MP_ZERO is the MP 0 anchor")
        if ignored:
            remarks.append(f"ignored {' '.join(ignored)!r}")
        if "mp_scale" in note and note["mp_scale"] == int(note["mp_scale"]):
            note["mp_scale"] = int(note["mp_scale"])
    elif kind == "yard_track":
        if not rest:
            return None, ["YARD_TRACK: note without a label"], False
        note["label"] = " ".join(rest)
        remarks.append("set its function")
    elif kind == "house_track" and rest:
        note["label"] = " ".join(rest)
    return note, remarks, switchback


def _facility_hint(layout: Layout, raw: NoteObject, note: dict) -> str | None:
    """Why a storage note looks like a facility, or None."""
    cats = layer_categories(layout)
    probe = ConventionNote(raw.id, raw.layer, raw.x, raw.y, "storage", note["id"])
    track, _ = snap_note(layout, probe)
    words = re.findall(r"[a-z]+", (note["id"] + " " + note.get("name", "")).lower())
    hinted = [_FACILITY_WORDS[w] for w in words if w in _FACILITY_WORDS]
    on_service = track is not None and cats.get(track.layer, ("",))[0] == "service"
    if not hinted and not on_service:
        return None
    why = "it is on service track" if on_service else "its name sounds like one"
    guess = f", type {hinted[0]!r}?" if hinted and hinted[0] in FACILITY_TYPES else ""
    return why + guess


def switchback_tails(layout: Layout, x: float, y: float) -> list[tuple[TrackObject, TrackObject]]:
    """(switch, tail) pairs near (x, y), nearest first: main turnouts whose
    points (endpoint 0) lead onto an off-main track."""
    main = _main_layers(layout)
    by_id = {t.id: t for t in layout.tracks}
    found = []
    for turnout in layout.tracks:
        if turnout.kind != "TURNOUT" or turnout.layer not in main or not turnout.endpoints:
            continue
        points = turnout.endpoints[0]
        tail = by_id.get(points.connected_to) if points.connected_to is not None else None
        if tail is None or tail.layer in main:
            continue
        d = math.hypot(points.x - x, points.y - y)
        if d <= SWITCHBACK_REACH:
            found.append((d, turnout, tail))
    found.sort(key=lambda f: f[0])
    return [(t, tail) for _, t, tail in found]


def plan(layout: Layout, next_id: int, tails: dict | None = None) -> Plan:
    """What to change. next_id: the first free object id for added notes;
    tails: {station id: tail track id} for switchbacks the user placed."""
    tails = {str(k): int(v) for k, v in (tails or {}).items()}
    by_id = {t.id: t for t in layout.tracks}
    result = Plan()
    existing_ids = set()
    for raw in layout.notes:
        if raw.op == _NOTE_OP_JSON:
            try:
                obj = json.loads(raw.text)
            except json.JSONDecodeError:
                continue
            if isinstance(obj, dict) and obj.get("kind") == "switchback":
                existing_ids.add(obj.get("id"))

    switchbacks: list[tuple[NoteObject, str]] = []
    for raw in layout.notes:
        if raw.op == _NOTE_OP_TEXT:
            note, remarks, swb = convert_text(raw.text)
            if note is None:
                if remarks:
                    result.for_user.append({"note_id": raw.id, "text": raw.text.strip(),
                                            "why": remarks[0]})
                continue
            if note["kind"] == "storage":
                hint = _facility_hint(layout, raw, note)
                if hint:
                    result.for_user.append({
                        "note_id": raw.id, "text": raw.text.strip(),
                        "why": f"a facility? ({hint}) Write a facility note with its "
                               "type, or keep it as storage"})
                    continue
            result.replace[raw.id] = note_line(raw.id, raw.layer, raw.x, raw.y, note_json(note))
            result.changes.append({"note_id": raw.id, "from": raw.text.strip(), "to": note,
                                   "remarks": remarks})
            if swb:
                switchbacks.append((raw, note["id"]))
        elif raw.op == _NOTE_OP_JSON:
            try:
                obj = json.loads(raw.text)
            except json.JSONDecodeError:
                continue
            if (isinstance(obj, dict) and obj.get("kind") == "station"
                    and "switchback" in obj):
                flag = obj.pop("switchback")
                result.replace[raw.id] = note_line(raw.id, raw.layer, raw.x, raw.y,
                                                   note_json(obj))
                result.changes.append({"note_id": raw.id, "from": raw.text, "to": obj,
                                       "remarks": ["switchback is a note of its own now"]})
                if flag is True and isinstance(obj.get("id"), str):
                    switchbacks.append((raw, obj["id"]))

    for raw, station in switchbacks:
        ident = f"{station}_SWB"
        if ident in existing_ids:
            result.for_user.append({"note_id": raw.id, "text": station,
                                    "why": f"switchback {ident} already exists"})
            continue
        if station in tails:
            tail = by_id.get(tails[station])
            if tail is None:
                result.for_user.append({"note_id": raw.id, "text": station,
                                        "why": f"switchback: no track {tails[station]}"})
                continue
            found = [(t, tl) for t, tl in switchback_tails(layout, raw.x, raw.y)
                     if tl.id == tail.id] or [(None, tail)]
        else:
            found = switchback_tails(layout, raw.x, raw.y)
        if len(found) != 1:
            result.for_user.append({
                "note_id": raw.id, "text": station,
                "why": ("switchback: no main switch whose points lead off the main "
                        f"within {SWITCHBACK_REACH:g} in" if not found else
                        "switchback: several possible tails; name the right one with "
                        f"tails={{{station!r}: <tail>}}"),
                "candidates": [{"switch": t.id, "tail": tl.id} for t, tl in found]})
            continue
        switch, tail = found[0]
        x, y = point_on_track(tail)
        note = {"kind": "switchback", "id": ident, "serves": station}
        result.new_notes.append((tail.layer, x, y, note))
        result.added.append({"note_id": next_id, "note": note, "track_id": tail.id,
                             "remarks": [f"tail {tail.id}, leaving switch {switch.id} "
                                         "through its points" if switch is not None else
                                         f"tail {tail.id}, as given"]})
        next_id += 1
        existing_ids.add(ident)
    return result


def apply_plan(lines: list[str], result: Plan, first_new_id: int) -> list[str]:
    """The file's lines with the plan applied."""
    out = []
    for line in lines:
        parts = line.split(None, 2)
        if (len(parts) >= 2 and parts[0] == "NOTE" and parts[1].isdigit()
                and int(parts[1]) in result.replace):
            out.append(result.replace[int(parts[1])])
        else:
            out.append(line)
    for k, (layer, x, y, note) in enumerate(result.new_notes):
        out.append(note_line(first_new_id + k, layer, x, y, note_json(note)))
    return out
