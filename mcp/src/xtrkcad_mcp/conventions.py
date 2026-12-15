"""Operating Data Conventions v1: reading convention notes and checking them.

The conventions say how a layout file records its railroad as built, in a
form an operating plan can use (spec: mcp/docs/operating-conventions.md once
stable). A fact tied to a place on the layout is a JSON Note there, with a
``kind`` and an ``id``; check_conventions() reports every rule the layout
breaks as an Issue with a stable rule id.

This module covers the note and id rules (phase 1), the Layer Group rules
(phase 2) and note placement (phase 3); mileposts.py computes MPs and station
limits and reports their rules (phase 4).
"""

from __future__ import annotations

import json
import math
from collections import deque
from dataclasses import asdict, dataclass, field

from .models import (
    SCALE_RATIOS,
    Layout,
    NoteObject,
    TrackObject,
    _normalize_angle,
    arc_polyline,
    cars_per_real_ft,
    category_from_layer_name,
)

CONVENTIONS_VERSION = 1

KINDS = (
    "railroad", "subdivision", "reference", "station", "yard_limit",
    "industry", "team_track", "staging", "yard_track", "house_track",
    "storage", "facility", "switchback", "terminus",
)
LOCATION_KINDS = ("station", "industry", "team_track", "staging")
# Car destinations: kinds with station, car_spots, car_types, loads_*.
_DESTINATION_KINDS = ("industry", "team_track")

# Kinds whose ids are unique within the kind. Location kinds share one
# namespace (checked separately); yard_limit, yard_track and house_track
# group notes by id (a location may have several house tracks).
_UNIQUE_ID_KINDS = (
    "railroad", "subdivision", "reference", "storage", "facility",
    "switchback",
)

YARD_FUNCTIONS = (
    "arrival", "departure", "arrival_departure", "classification",
    "runaround", "lead", "interchange", "caboose", "rip", "storage",
    "engine",
)
INDUSTRY_FUNCTIONS = ("loading", "empties", "loads", "service", "lead")
STAGING_FUNCTIONS = ("staging",) + YARD_FUNCTIONS
_FUNCTIONS_BY_YARD_KIND = {
    "station": YARD_FUNCTIONS,
    "industry": INDUSTRY_FUNCTIONS,
    "team_track": INDUSTRY_FUNCTIONS,
    "staging": STAGING_FUNCTIONS,
}

FACILITY_TYPES = (
    "ice", "engine_service", "turntable", "fuel", "water", "sand", "coal",
    "ash", "scale", "car_repair",
)
MP_UNITS = ("in", "ft", "cm", "m")

# AAR mechanical designations (spec 7). Extra codes come from the equipment
# source once one is given.
AAR_CAR_TYPES = frozenset({
    # box cars
    "XM", "XA", "XAP", "XAR", "XF", "XI", "XL", "XLI", "XMI", "XP", "XR",
    # refrigerator cars
    "RA", "RB", "RBL", "RP", "RPL", "RS",
    # stock cars
    "SM", "SA", "SC",
    # flat cars
    "FA", "FB", "FC", "FD", "FL", "FM", "FMS", "FW",
    # gondolas
    "GA", "GB", "GD", "GH", "GS", "GT",
    # hoppers and covered hoppers
    "HD", "HFA", "HK", "HM", "HMA", "HT", "HTS", "LO", "LP",
    # tank cars
    "TA", "TG", "TM", "TP",
    # caboose, maintenance of way, passenger
    "NE", "MW", "PA", "PB", "PO", "PS", "PD", "BH",
})

# Reserved Layer Group names that give their layers a category (spec 3.1),
# matched case-insensitively. Values are the category keys the reports use.
CATEGORY_GROUPS = {
    "mainline": "mainline", "passing": "passing", "staging": "staging",
    "storage": "storage", "service": "service", "connecting": "connecting",
    "scenery": "scenery", "ignore": "ignore",
}
# Categories whose layers belong to no railroad.
_UNOWNED_CATEGORIES = ("scenery", "ignore")

_SEVERITY_ORDER = ("error", "warning", "info")

# A note's position is data: it snaps to the nearest track on its own layer
# (spec 4.0). Layout inches.
SNAP_WARN = 3.0      # farther than a note normally sits from its track
SNAP_ERROR = 24.0    # nothing this close on the layer: the note is misplaced
CAR_SPOTS_DEFAULT = 2   # an industry's or team track's car spots (spec 4.5)

# Kinds whose notes have no position (spec 4.1).
_UNPOSITIONED_KINDS = ("railroad", "subdivision")

# v0 text-prefix notes (spec 9, compatibility).
_TEXT_PREFIXES = (
    "STATION:", "STORAGE:", "INDUSTRY:", "REFERENCE:", "YARD_TRACK:",
    "HOUSE_TRACK:",
)

_NOTE_OP_TEXT = 0
_NOTE_OP_JSON = 3

# Field types, by field name (the same name means the same thing in every
# kind). Unknown fields are kept and never checked (spec 4.0).
_STR_FIELDS = (
    "name", "railroad", "subdivision", "ref_tag", "station", "label",
    "function", "location", "serves", "type", "group", "reporting_marks",
    "mp_unit",
)
_BOOL_FIELDS = ("terminus", "mp_at_note")
_STR_LIST_FIELDS = ("car_types", "loads_in", "loads_out", "railroads")


@dataclass
class Issue:
    """One broken rule. ``rule`` is the stable id that tests and docs match."""
    severity: str          # "error" | "warning" | "info"
    rule: str
    message: str
    hint: str = ""
    note_id: int | None = None
    layer: int | None = None
    group: str | None = None
    track_id: int | None = None
    x: float | None = None
    y: float | None = None

    def as_dict(self) -> dict:
        return asdict(self)


@dataclass
class ConventionNote:
    """A JSON Note with a known ``kind`` and an ``id``.

    railroad and subdivision are resolved by resolve_ownership(): the note's
    own field, else the railroad/subdivision whose Layer Group holds the
    note's layer, else the layout's only one, else None.
    """
    note_id: int
    layer: int
    x: float
    y: float
    kind: str
    id: str
    fields: dict = field(default_factory=dict)
    railroad: str | None = None
    subdivision: str | None = None

    def str_field(self, key: str) -> str | None:
        """fields[key] when it is a non-empty string, else None."""
        value = self.fields.get(key)
        return value if isinstance(value, str) and value else None

    def str_list_field(self, key: str) -> list[str]:
        value = self.fields.get(key)
        if not isinstance(value, list):
            return []
        return [v for v in value if isinstance(v, str)]


def _note_issue(severity: str, rule: str, message: str, note: NoteObject | ConventionNote,
                hint: str = "") -> Issue:
    note_id = note.id if isinstance(note, NoteObject) else note.note_id
    return Issue(severity, rule, message, hint=hint, note_id=note_id,
                 layer=note.layer, x=note.x, y=note.y)


def _is_number(value) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _field_type_problems(fields: dict) -> list[str]:
    """The known fields in ``fields`` whose value has the wrong type."""
    bad = []
    for key in _STR_FIELDS:
        if key in fields and not isinstance(fields[key], str):
            bad.append(f"{key} must be a string")
    for key in _BOOL_FIELDS:
        if key in fields and not isinstance(fields[key], bool):
            bad.append(f"{key} must be true or false")
    for key in _STR_LIST_FIELDS:
        if key in fields:
            value = fields[key]
            if not isinstance(value, list) or not all(isinstance(v, str) for v in value):
                bad.append(f"{key} must be a list of strings")
    if "car_length" in fields and not (_is_number(fields["car_length"])
                                       and fields["car_length"] > 0):
        bad.append("car_length must be a number above 0 (scale feet)")
    if "mp" in fields and not _is_number(fields["mp"]):
        bad.append("mp must be a number")
    if "mp_scale" in fields and not (_is_number(fields["mp_scale"]) and fields["mp_scale"] > 0):
        bad.append("mp_scale must be a number above 0")
    if "car_spots" in fields:
        value = fields["car_spots"]
        if not (isinstance(value, int) and not isinstance(value, bool) and value > 0):
            bad.append("car_spots must be a whole number above 0")
    if "switches" in fields:
        value = fields["switches"]
        if not isinstance(value, list) or not all(
                isinstance(v, int) and not isinstance(v, bool) for v in value):
            bad.append("switches must be a list of track ids")
    return bad


def read_convention_notes(layout: Layout) -> tuple[list[ConventionNote], list[Issue]]:
    """Read the layout's convention notes.

    Returns the notes, with ownership resolved, and the issues found while
    reading them: invalid JSON, an unknown kind, a missing id, wrong field
    types, v0 text-prefix notes. Notes with an unknown kind or no id are
    reported and left out of the result.
    """
    notes: list[ConventionNote] = []
    issues: list[Issue] = []
    for raw in layout.notes:
        if raw.op == _NOTE_OP_TEXT:
            if raw.text.strip().upper().startswith(_TEXT_PREFIXES):
                issues.append(_note_issue(
                    "info", "NOTE_TEXT_PREFIX",
                    f"Text-prefix note {raw.text.strip()[:40]!r} (conventions v0)",
                    raw, hint="Upgrade it to a JSON Note with apply_conventions."))
            continue
        if raw.op != _NOTE_OP_JSON:
            continue
        try:
            obj = json.loads(raw.text)
        except (json.JSONDecodeError, TypeError):
            obj = None
        if not isinstance(obj, dict):
            if '"kind"' in raw.text:
                issues.append(_note_issue(
                    "error", "NOTE_INVALID_JSON",
                    "JSON Note with a \"kind\" is not a valid JSON object", raw,
                    hint="Fix the JSON in the note's Properties."))
            continue
        if "kind" not in obj:
            continue        # some other JSON Note, not ours
        kind = obj["kind"]
        if kind not in KINDS:
            issues.append(_note_issue(
                "error", "NOTE_UNKNOWN_KIND", f"Unknown kind {kind!r}", raw,
                hint="Kinds: " + ", ".join(KINDS)))
            continue
        ident = obj.get("id")
        if not isinstance(ident, str) or not ident.strip():
            issues.append(_note_issue(
                "error", "NOTE_MISSING_ID", f"{kind} note without an id", raw,
                hint="Every convention note needs a non-empty string id."))
            continue
        for problem in _field_type_problems(obj):
            issues.append(_note_issue(
                "error", "NOTE_FIELD_TYPE", f"{kind} {ident}: {problem}", raw))
        notes.append(ConventionNote(
            note_id=raw.id, layer=raw.layer, x=raw.x, y=raw.y, kind=kind,
            id=ident.strip(), fields=obj))
    resolve_ownership(layout, notes)
    return notes, issues


def _group_layers(layout: Layout) -> dict[str, set[int]]:
    """Layer Group name (lower case) -> its layers. Names match like the
    layers/groups filter on the report tools: case-insensitively."""
    groups: dict[str, set[int]] = {}
    for g in layout.layer_groups:
        groups.setdefault(g.name.lower(), set()).update(g.layers)
    return groups


def track_layers(layout: Layout) -> set[int]:
    """Layers holding at least one track object."""
    return {t.layer for t in layout.tracks}


def layer_categories(layout: Layout) -> dict[int, tuple[str, str]]:
    """Each layer's category and where it came from (spec 3.1).

    Returns layer index -> (category, source); source is "group" (the first
    category Layer Group holding the layer), "name" (the L<n>-Suffix layer
    name) or "default" (mainline).
    """
    by_group: dict[int, str] = {}
    for g in layout.layer_groups:
        cat = CATEGORY_GROUPS.get(g.name.lower())
        if cat is None:
            continue
        for idx in g.layers:
            by_group.setdefault(idx, cat)
    result: dict[int, tuple[str, str]] = {}
    for idx, info in layout.layers.items():
        if idx in by_group:
            result[idx] = (by_group[idx], "group")
            continue
        inferred = category_from_layer_name(info.name)
        result[idx] = (inferred, "name") if inferred else ("mainline", "default")
    return result


def resolve_ownership(layout: Layout, notes: list[ConventionNote]) -> None:
    """Set each note's railroad and subdivision (see ConventionNote)."""
    groups = _group_layers(layout)
    railroads = [n for n in notes if n.kind == "railroad"]
    subdivisions = [n for n in notes if n.kind == "subdivision"]
    only_railroad = railroads[0].id if len(railroads) == 1 else None

    def _owner_by_group(owners: list[ConventionNote], layer: int) -> str | None:
        hits = {o.id for o in owners
                if layer in groups.get((o.str_field("group") or "").lower(), set())}
        return hits.pop() if len(hits) == 1 else None

    for sub in subdivisions:
        sub.railroad = sub.str_field("railroad") or only_railroad
    sub_railroad = {s.id: s.railroad for s in subdivisions}

    for note in notes:
        if note.kind in ("railroad", "subdivision"):
            continue
        note.railroad = (note.str_field("railroad")
                         or _owner_by_group(railroads, note.layer)
                         or only_railroad)
        sub = note.str_field("subdivision") or _owner_by_group(subdivisions, note.layer)
        if sub is None:
            candidates = [s.id for s in subdivisions
                          if note.railroad is None or s.railroad in (None, note.railroad)]
            sub = candidates[0] if len(candidates) == 1 else None
        note.subdivision = sub
        if note.railroad is None and sub is not None:
            note.railroad = sub_railroad.get(sub)


def _a_kind(kind: str) -> str:
    """A note kind as a reader says it, with its article: "an industry"."""
    words = kind.replace("_", " ")
    return ("an " if words[0] in "aeiou" else "a ") + words


def _check_ids(notes: list[ConventionNote], issues: list[Issue]) -> dict[str, str]:
    """Duplicate-id rules. Returns location id -> its kind."""
    locations: dict[str, list[ConventionNote]] = {}
    for note in notes:
        if note.kind in LOCATION_KINDS:
            locations.setdefault(note.id, []).append(note)

    location_kind: dict[str, str] = {}
    for loc_id, group in locations.items():
        first = group[0]
        location_kind[loc_id] = first.kind
        if all(n.kind == "station" for n in group):
            _check_joint_station(group, issues)
            continue
        for extra in group[1:]:
            issues.append(_note_issue(
                "error", "ID_DUPLICATE_LOCATION",
                f"Location id {loc_id!r} is used by {_a_kind(first.kind)} and "
                f"{_a_kind(extra.kind)}"
                if extra.kind != first.kind else
                f"Two {extra.kind} notes with id {loc_id!r}",
                extra, hint="Stations, industries, team tracks and staging yards share one id namespace."))

    for kind in _UNIQUE_ID_KINDS:
        seen: dict[str, ConventionNote] = {}
        for note in notes:
            if note.kind != kind:
                continue
            if note.id in seen:
                issues.append(_note_issue(
                    "error", "ID_DUPLICATE", f"Two {kind} notes with id {note.id!r}", note))
            else:
                seen[note.id] = note
    return location_kind


def _check_joint_station(group: list[ConventionNote], issues: list[Issue]) -> None:
    """Station notes sharing an id: one per subdivision (spec 4.3)."""
    if len(group) < 2:
        return
    seen: set[tuple[str | None, str | None]] = set()
    for note in group:
        key = (note.railroad, note.subdivision)
        if key in seen:
            issues.append(_note_issue(
                "error", "STATION_JOINT_SAME_SUBDIVISION",
                f"Two station notes for {note.id!r} in one subdivision", note,
                hint="A joint station has one station note per subdivision; "
                     "check the note's layer groups or its railroad/subdivision."))
        seen.add(key)
    names = {n.str_field("name") for n in group} - {None}
    if len(names) > 1:
        issues.append(_note_issue(
            "warning", "STATION_JOINT_NAME_MISMATCH",
            f"Station {group[0].id!r} has different names: {', '.join(sorted(names))}",
            group[0], hint="Give the name on one note, or the same on all."))


def _check_references(notes: list[ConventionNote], location_kind: dict[str, str],
                      issues: list[Issue]) -> None:
    railroad_ids = {n.id for n in notes if n.kind == "railroad"}
    subdivision_ids = {n.id for n in notes if n.kind == "subdivision"}
    reference_ids = {n.id for n in notes if n.kind == "reference"}

    def unknown_railroad(note: ConventionNote, rr: str) -> None:
        hint = ("Add a railroad note for it." if not railroad_ids
                else "Railroads: " + ", ".join(sorted(railroad_ids)))
        issues.append(_note_issue(
            "error", "REF_UNKNOWN_RAILROAD",
            f"{note.kind} {note.id}: unknown railroad {rr!r}", note, hint=hint))

    def unknown_location(note: ConventionNote, key: str, loc: str, kinds: str) -> None:
        issues.append(_note_issue(
            "error", "REF_UNKNOWN_LOCATION",
            f"{note.kind} {note.id}: {key} {loc!r} is no {kinds}", note))

    for note in notes:
        rr = note.str_field("railroad")
        if rr is not None and note.kind != "railroad" and rr not in railroad_ids:
            unknown_railroad(note, rr)
        sub = note.str_field("subdivision")
        if sub is not None and note.kind != "subdivision" and sub not in subdivision_ids:
            issues.append(_note_issue(
                "error", "REF_UNKNOWN_SUBDIVISION",
                f"{note.kind} {note.id}: unknown subdivision {sub!r}", note))
        for listed in note.str_list_field("railroads"):
            if listed not in railroad_ids:
                unknown_railroad(note, listed)

        if note.kind == "subdivision" and rr is None and len(railroad_ids) > 1:
            issues.append(_note_issue(
                "error", "SUBDIVISION_NO_RAILROAD",
                f"Subdivision {note.id!r} doesn't say its railroad", note,
                hint="With more than one railroad, a subdivision needs \"railroad\"."))
        elif note.kind == "station":
            tag = note.str_field("ref_tag")
            if tag is not None and tag not in reference_ids:
                issues.append(_note_issue(
                    "error", "REF_UNKNOWN_REFERENCE",
                    f"Station {note.id}: ref_tag {tag!r} names no reference note", note))
        elif note.kind in _DESTINATION_KINDS:
            station = note.str_field("station")
            if station is not None:
                if station not in location_kind:
                    unknown_location(note, "station", station, "location")
                elif location_kind[station] != "station":
                    issues.append(_note_issue(
                        "error", "STATION_REF_NOT_STATION",
                        f"{note.kind} {note.id}: {station!r} is a "
                        f"{location_kind[station]}, not a station", note))
            elif note.kind == "team_track":
                issues.append(_note_issue(
                    "info", "TEAM_TRACK_TIMETABLE_STATION",
                    f"Team track {note.id} names no station: it is a timetable "
                    f"station itself", note,
                    hint='Give "station" if it is switched from a nearby station.'))
        elif note.kind == "yard_track":
            if note.id not in location_kind:
                unknown_location(note, "id", note.id,
                                 "station, industry, team track or staging yard")
        elif note.kind == "house_track":
            if location_kind.get(note.id) not in ("station", "industry"):
                unknown_location(note, "id", note.id, "station or industry")
        elif note.kind == "facility":
            loc = note.str_field("location")
            if loc is not None and loc not in location_kind:
                unknown_location(note, "location", loc, "location")
        elif note.kind == "terminus":
            if location_kind.get(note.id) != "station":
                issues.append(_note_issue(
                    "error", "TERMINUS_UNKNOWN_STATION",
                    f"Terminus note {note.id!r} names no station", note,
                    hint="Its id is the terminus station's id."))
            elif not any(n.kind == "station" and n.id == note.id
                         and n.fields.get("terminus") is True for n in notes):
                issues.append(_note_issue(
                    "warning", "TERMINUS_STATION_NOT_TERMINUS",
                    f"Terminus note for {note.id!r}, but the station isn't marked terminus",
                    note, hint='Add "terminus": true to the station note.'))
        elif note.kind == "switchback":
            serves = note.str_field("serves")
            if serves is not None and serves not in location_kind:
                unknown_location(note, "serves", serves, "location")


def _check_yard_tracks(notes: list[ConventionNote], location_kind: dict[str, str],
                       issues: list[Issue]) -> None:
    railroad_ids = {n.id for n in notes if n.kind == "railroad"}
    labels: set[tuple[str, str]] = set()
    all_functions = set(YARD_FUNCTIONS) | set(INDUSTRY_FUNCTIONS) | set(STAGING_FUNCTIONS)
    for note in notes:
        if note.kind != "yard_track":
            continue
        label = note.str_field("label")
        name = f"{note.id} {label}" if label else note.id
        if label is None:
            issues.append(_note_issue(
                "error", "YARD_TRACK_MISSING_LABEL",
                f"Yard track of {note.id!r} without a label", note))
        elif (note.id, label) in labels:
            issues.append(_note_issue(
                "error", "YARD_TRACK_DUPLICATE_LABEL",
                f"Two tracks labelled {label!r} in {note.id!r}", note))
        else:
            labels.add((note.id, label))

        function = note.str_field("function")
        if function is None:
            issues.append(_note_issue(
                "info", "YARD_TRACK_NO_FUNCTION",
                f"Yard track {name} has no function",
                note))
            continue
        yard_kind = location_kind.get(note.id)
        allowed = _FUNCTIONS_BY_YARD_KIND.get(yard_kind, tuple(all_functions))
        if function not in allowed:
            issues.append(_note_issue(
                "error", "YARD_TRACK_BAD_FUNCTION",
                f"Yard track {name}: function {function!r} "
                f"is not one for a {yard_kind or 'yard'}", note,
                hint="Functions: " + ", ".join(sorted(allowed))))
        if function == "interchange":
            known = set(note.str_list_field("railroads")) & railroad_ids
            if len(known) < 2:
                issues.append(_note_issue(
                    "error", "INTERCHANGE_RAILROADS",
                    f"Interchange track {name} needs the 2 or more "
                    f"railroads that exchange cars there", note,
                    hint='Add "railroads": ["A", "B"] naming railroad notes.'))


def _check_house_tracks(notes: list[ConventionNote], issues: list[Issue]) -> None:
    """A location may have several house tracks; then each needs its own label."""
    by_location: dict[str, list[ConventionNote]] = {}
    for note in notes:
        if note.kind == "house_track":
            by_location.setdefault(note.id, []).append(note)
    for loc_id, group in by_location.items():
        if len(group) < 2:
            continue
        seen: set[str] = set()
        for note in group:
            label = note.str_field("label")
            if label is None or label in seen:
                issues.append(_note_issue(
                    "error", "HOUSE_TRACK_LABEL",
                    f"{len(group)} house tracks at {loc_id!r}: "
                    + ("this one has no label" if label is None
                       else f"label {label!r} is used twice"),
                    note, hint="With several house tracks, give each its own \"label\"."))
            else:
                seen.add(label)


def _check_kind_fields(notes: list[ConventionNote], issues: list[Issue]) -> None:
    for note in notes:
        if note.kind in _DESTINATION_KINDS:
            if "car_spots" not in note.fields:
                issues.append(_note_issue(
                    "info", "CAR_SPOTS_DEFAULT",
                    f"{note.kind} {note.id}: car_spots not given, 2 used", note))
            unknown = [c for c in note.str_list_field("car_types") if c not in AAR_CAR_TYPES]
            if unknown:
                issues.append(_note_issue(
                    "warning", "UNKNOWN_CAR_TYPE",
                    f"{note.kind} {note.id}: unknown car type(s) {', '.join(unknown)}", note,
                    hint="Use AAR mechanical designations (XM, HM, TM, ...)."))
        elif note.kind == "facility":
            ftype = note.fields.get("type")
            if ftype not in FACILITY_TYPES:
                issues.append(_note_issue(
                    "error", "FACILITY_BAD_TYPE",
                    f"Facility {note.id}: type {ftype!r} is not a facility type", note,
                    hint="Types: " + ", ".join(FACILITY_TYPES)))
        elif note.kind == "reference":
            unit = note.fields.get("mp_unit")
            if isinstance(unit, str) and unit not in MP_UNITS:
                issues.append(_note_issue(
                    "error", "REFERENCE_BAD_UNIT",
                    f"Reference {note.id}: mp_unit {unit!r} is not one of "
                    f"{', '.join(MP_UNITS)}", note))


def _layer_name(layout: Layout, layer: int) -> str:
    return layout.layers[layer].name if layer in layout.layers else f"Layer {layer}"


def _layer_issue(severity: str, rule: str, message: str, layer: int,
                 hint: str = "", group: str | None = None) -> Issue:
    return Issue(severity, rule, message, hint=hint, layer=layer, group=group)


def _check_passing_joins(layout: Layout, issues: list[Issue]) -> None:
    """A passing track leaves the main at a turnout. One joined straight to
    main track (not a turnout) is usually a piece drawn on the wrong layer:
    XTrkCAD puts a new track on the current layer, not on the layer of the
    track it joins. The station's siding then can't be found."""
    categories = layer_categories(layout)
    by_id = {t.id: t for t in layout.tracks}

    def category(track: TrackObject) -> str:
        return categories.get(track.layer, ("",))[0]

    for track in layout.tracks:
        if track.kind == "TURNOUT" or category(track) != "passing":
            continue
        for ep in track.endpoints:
            other = by_id.get(ep.connected_to) if ep.connected_to is not None else None
            if other is None or other.kind == "TURNOUT" or category(other) != "mainline":
                continue
            issues.append(Issue(
                "warning", "PASSING_JOINS_MAIN",
                f"Passing track {track.id} ({_layer_name(layout, track.layer)}) joins main "
                f"track {other.id} ({_layer_name(layout, other.layer)}) without a turnout",
                hint="Probably a piece drawn on the wrong layer (a new track goes on the "
                     "current layer): move one of them to the other's layer.",
                layer=track.layer, track_id=track.id, x=ep.x, y=ep.y))


def _check_groups(layout: Layout, notes: list[ConventionNote], issues: list[Issue]) -> None:
    """Category, railroad and subdivision Layer Group rules (spec 3.1, 3.2)."""
    with_track = track_layers(layout)

    category_groups: dict[int, list[str]] = {}
    for g in layout.layer_groups:
        if g.name.lower() in CATEGORY_GROUPS:
            for idx in g.layers:
                category_groups.setdefault(idx, []).append(g.name)
    for idx, names in sorted(category_groups.items()):
        if len(names) > 1:
            issues.append(_layer_issue(
                "error", "CATEGORY_LAYER_IN_TWO",
                f"Layer {_layer_name(layout, idx)} is in category groups "
                + " and ".join(names), idx, group=names[1],
                hint="A layer has one category; take it out of all but one group."))

    categories = layer_categories(layout)
    for idx in sorted(with_track):
        if idx in category_groups:
            continue
        cat, source = categories.get(idx, ("mainline", "default"))
        how = "from its name" if source == "name" else "by default"
        issues.append(_layer_issue(
            "warning", "CATEGORY_LAYER_NONE",
            f"Track layer {_layer_name(layout, idx)} is in no category group; {cat} {how}",
            idx,
            hint="Add it to one of: " + ", ".join(n.capitalize() for n in CATEGORY_GROUPS)))

    groups = _group_layers(layout)
    for kind, rule in (("railroad", "RAILROAD_LAYER_IN_TWO"),
                       ("subdivision", "SUBDIVISION_LAYER_IN_TWO")):
        owners: dict[int, list[str]] = {}
        seen_groups: set[str] = set()
        for note in notes:
            if note.kind != kind:
                continue
            gname = note.str_field("group")
            if gname is None:
                continue
            if gname.lower() not in groups:
                issues.append(Issue(
                    "error", "GROUP_UNKNOWN",
                    f"{kind} {note.id}: Layer Group {gname!r} doesn't exist",
                    hint="Groups: " + (", ".join(g.name for g in layout.layer_groups) or "none"),
                    note_id=note.note_id, layer=note.layer, x=note.x, y=note.y,
                    group=gname))
                continue
            if kind == "subdivision" and gname.lower() in seen_groups:
                continue        # subdivisions may share one group (spec 4.1)
            seen_groups.add(gname.lower())
            for idx in groups[gname.lower()]:
                owners.setdefault(idx, []).append(note.id)
        for idx, ids in sorted(owners.items()):
            if len(ids) > 1:
                issues.append(_layer_issue(
                    "error", rule,
                    f"Layer {_layer_name(layout, idx)} is in the groups of "
                    f"{kind}s {' and '.join(ids)}", idx))
        if kind == "railroad" and sum(1 for n in notes if n.kind == "railroad") > 1:
            for idx in sorted(with_track):
                if idx in owners or categories.get(idx, ("",))[0] in _UNOWNED_CATEGORIES:
                    continue
                issues.append(_layer_issue(
                    "warning", "RAILROAD_LAYER_NONE",
                    f"Track layer {_layer_name(layout, idx)} belongs to no railroad", idx,
                    hint="Add it to a railroad's Layer Group (the railroad note's \"group\")."))


# -- phase 3: placement ------------------------------------------------------

def _point_segment_distance(px: float, py: float, x0: float, y0: float,
                            x1: float, y1: float) -> float:
    dx, dy = x1 - x0, y1 - y0
    seg_sq = dx * dx + dy * dy
    if seg_sq < 1e-12:
        return math.hypot(px - x0, py - y0)
    t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / seg_sq))
    return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))


def _track_polylines(track: TrackObject) -> list[list[tuple[float, float]]]:
    """The track's shape as polylines: the arc for a curve, the chord from
    the points to each other end for a turnout, else the end-to-end chord
    (Cornu and Bezier tracks are approximated by it)."""
    eps = track.endpoints
    if len(eps) < 2:
        return []
    if track.kind == "CURVE" and track.extra.get("radius", 0.0) > 0.0:
        arc_deg = _normalize_angle(eps[1].angle - eps[0].angle + 180.0)
        return [arc_polyline(track.extra["cx"], track.extra["cy"], track.extra["radius"],
                             eps[0].x, eps[0].y, eps[1].x, eps[1].y, arc_deg, n=64)]
    if track.kind == "TURNOUT":
        return [[(eps[0].x, eps[0].y), (ep.x, ep.y)] for ep in eps[1:]]
    return [[(eps[0].x, eps[0].y), (eps[1].x, eps[1].y)]]


def track_distance(track: TrackObject, x: float, y: float) -> float:
    """Distance from (x, y) to the track (see _track_polylines)."""
    best = math.inf
    for line in _track_polylines(track):
        for (x0, y0), (x1, y1) in zip(line, line[1:]):
            best = min(best, _point_segment_distance(x, y, x0, y0, x1, y1))
    return best


def snap_note(layout: Layout, note: ConventionNote) -> tuple[TrackObject | None, float]:
    """The nearest track on the note's own layer, and its distance."""
    best, best_d = None, math.inf
    for track in layout.tracks:
        if track.layer != note.layer:
            continue
        d = track_distance(track, note.x, note.y)
        if d < best_d:
            best, best_d = track, d
    return best, best_d


def _other_layer_hint(layout: Layout, note: ConventionNote) -> str:
    """When the note sits on a track of another layer, say so: the usual
    cause is a note saved on the wrong layer."""
    best, best_d = None, SNAP_WARN
    for track in layout.tracks:
        if track.layer == note.layer:
            continue
        d = track_distance(track, note.x, note.y)
        if d <= best_d:
            best, best_d = track, d
    if best is None:
        return ""
    return (f"It is on track {best.id} of layer {_layer_name(layout, best.layer)}: "
            f"move the note to that layer.")


def _main_layers(layout: Layout) -> set[int]:
    return {idx for idx, (cat, _) in layer_categories(layout).items() if cat == "mainline"}


def _placed_issue(severity: str, rule: str, message: str, note: ConventionNote,
                  track: TrackObject | None, hint: str = "") -> Issue:
    issue = _note_issue(severity, rule, message, note, hint=hint)
    issue.track_id = track.id if track is not None else None
    return issue


def main_turnouts_from(layout: Layout, start: TrackObject, main: set[int]) -> list[TrackObject]:
    """The main-layer turnouts reached from a track off the main without
    crossing main track, nearest first: where a spur, a switchback's tail
    or a team track's track leaves the main."""
    by_id = {t.id: t for t in layout.tracks}
    seen = {start.id}
    queue = deque([start])
    found = []
    while queue:
        track = queue.popleft()
        for ep in track.endpoints:
            nxt = by_id.get(ep.connected_to) if ep.connected_to is not None else None
            if nxt is None or nxt.id in seen:
                continue
            seen.add(nxt.id)
            if nxt.layer in main:
                if nxt.kind == "TURNOUT":
                    found.append(nxt)
                continue
            queue.append(nxt)
    return found


def _check_placement(layout: Layout, notes: list[ConventionNote],
                     issues: list[Issue]) -> dict[int, TrackObject]:
    """Spec 4.0 positions, 4.2 anchors, 4.3 stations, 4.4 YL boards, 4.5
    industries on main, 4.9. Returns note id -> the track it snapped to."""
    main = _main_layers(layout)
    passing = {idx for idx, (cat, _) in layer_categories(layout).items() if cat == "passing"}
    snapped: dict[int, TrackObject] = {}
    for note in notes:
        if note.kind in _UNPOSITIONED_KINDS:
            continue
        track, dist = snap_note(layout, note)
        if track is None or dist > SNAP_ERROR:
            issues.append(_placed_issue(
                "error", "NOTE_NO_TRACK",
                f"{note.kind} {note.id}: no track on its layer within {SNAP_ERROR:g} in",
                note, None, hint=_other_layer_hint(layout, note)
                or "Move the note onto its track, or onto the track's layer."))
            continue
        snapped[note.note_id] = track
        if dist > SNAP_WARN:
            issues.append(_placed_issue(
                "warning", "NOTE_FAR_FROM_TRACK",
                f"{note.kind} {note.id}: {dist:.1f} in from the nearest track ({track.id})",
                note, track, hint=_other_layer_hint(layout, note)
                or "A note's position is data; place it on its track."))

    by_id = {t.id: t for t in layout.tracks}
    stations_terminus = {n.id for n in notes
                         if n.kind == "station" and n.fields.get("terminus") is True}
    boards: dict[str, list[ConventionNote]] = {}
    for note in notes:
        track = snapped.get(note.note_id)
        if track is None:
            continue
        on_main = track.layer in main
        if note.kind == "reference" and _is_number(note.fields.get("mp")) and not on_main:
            issues.append(_placed_issue(
                "error", "ANCHOR_NOT_ON_MAIN",
                f"MP anchor {note.id} is not on main track", note, track))
        elif note.kind == "station" and not on_main and note.str_field("ref_tag") is None:
            # with ref_tag the note may sit off the main (spec 4.3)
            issues.append(_placed_issue(
                "warning", "STATION_NOT_ON_MAIN",
                f"Station {note.id} is not on main track", note, track,
                hint="Place a station note on the main at the station."))
        elif note.kind == "yard_limit":
            if not on_main:
                issues.append(_placed_issue(
                    "error", "YARD_LIMIT_NOT_ON_MAIN",
                    f"Yard-limit board {note.id} is not on main track", note, track))
            else:
                boards.setdefault(note.id, []).append(note)
        elif note.kind in _DESTINATION_KINDS and (on_main or track.layer in passing):
            # Allowed (spec 4.5, v1.1): usually a timetable stop. Info, so
            # the Op Density report can keep its spots out of storage.
            where = "main" if on_main else "passing"
            issues.append(_placed_issue(
                "info", "INDUSTRY_ON_MAIN",
                f"{note.kind} {note.id} is on {where} track", note, track))
        elif note.kind == "switchback":
            _check_switchback(layout, note, track, main, by_id, issues)
        elif note.kind == "terminus" and (track.kind != "TURNOUT" or not on_main):
            issues.append(_placed_issue(
                "error", "TERMINUS_NOT_AT_SWITCH",
                f"Terminus {note.id}: not on a main-track switch", note, track,
                hint="Place it on the switch where the terminus starts; the track beyond "
                     "the switch's legs is the terminus."))

    for yl_id, group in boards.items():
        if len(group) > 2:
            for extra in group[2:]:
                issues.append(_placed_issue(
                    "error", "YARD_LIMIT_TOO_MANY",
                    f"Yard limit {yl_id} has {len(group)} boards (2 at most)",
                    extra, snapped[extra.note_id]))
        elif len(group) == 1:
            note = group[0]
            # Only a terminus's zone runs to the end of the line: trains meet
            # its board from one side only (spec 4.4).
            if yl_id in stations_terminus:
                continue
            issues.append(_placed_issue(
                "warning", "YARD_LIMIT_ONE_BOARD",
                f"Yard limit {yl_id} has one board, and isn't a terminus",
                note, snapped[note.note_id],
                hint="Add the second board, at the other end of the zone; one board is "
                     "enough only for a terminus station."))
    return snapped


def _check_switchback(layout: Layout, note: ConventionNote, tail: TrackObject,
                      main: set[int], by_id: dict[int, TrackObject],
                      issues: list[Issue]) -> None:
    if tail.layer in main:
        issues.append(_placed_issue(
            "error", "SWITCHBACK_TAIL_ON_MAIN",
            f"Switchback {note.id}: its tail track ({tail.id}) is on a Mainline layer",
            note, tail, hint="The tail track is never main track; put it on its own layer."))
        return
    switches = note.fields.get("switches")
    if isinstance(switches, list) and switches:
        for sw in switches:
            track = by_id.get(sw) if isinstance(sw, int) else None
            if track is None or track.kind != "TURNOUT" or track.layer not in main:
                issues.append(_placed_issue(
                    "error", "SWITCHBACK_BAD_SWITCH",
                    f"Switchback {note.id}: switch {sw!r} is not a turnout on main track",
                    note, tail))
        return
    found = main_turnouts_from(layout, tail, main)
    if not found:
        issues.append(_placed_issue(
            "error", "SWITCHBACK_NO_SWITCH",
            f"Switchback {note.id}: no main-track turnout where its tail track leaves",
            note, tail, hint='Give the switch(es) as "switches": [track ids].'))
    elif len(found) > 1:
        issues.append(_placed_issue(
            "warning", "SWITCHBACK_SWITCH_AMBIGUOUS",
            f"Switchback {note.id}: its tail track reaches main turnouts "
            + ", ".join(str(t.id) for t in found), note, tail,
            hint='Say which act as the switchback switch: "switches": [track ids].'))


def note_usable_length(layout: Layout, note: ConventionNote,
                       track: TrackObject) -> tuple[int, float | None]:
    """The track a note marks and its usable length in model inches: the
    connected non-turnout tracks between their clearance points (where a
    car no longer fouls the turnout's other leg; clearance.py). A note on a
    turnout measures the nearest non-turnout track instead (None when there
    is none)."""
    from .clearance import clear_usable_length
    from .stations import _snap_to_segment
    if track.kind == "TURNOUT":
        tid, _t, _d = _snap_to_segment(layout, note.x, note.y, note.layer,
                                       exclude_turnouts=True)
        if tid < 0:
            return track.id, None
        track = next(t for t in layout.tracks if t.id == tid)
    return track.id, clear_usable_length(layout, track.id)


@dataclass
class CarBasis:
    """The car length capacities are counted in (spec 4.1 ``car_length``):
    scale feet over the couplers, set on a railroad note and overridden by
    a subdivision's. Where none is set, the scale's default car (Fugate: HO
    2 per model foot, about 43.5 ft)."""
    scale: str
    by_owner: dict[tuple[str | None, str | None], float] = field(default_factory=dict)
    by_layer: dict[int, float] = field(default_factory=dict)
    layout_ft: float | None = None   # one length for the whole layout, if there is one
    mixed: bool = False              # track layers with different car lengths

    def default_ft(self) -> float:
        """The scale's default car, in scale feet."""
        return SCALE_RATIOS.get(self.scale, 87.1) / cars_per_real_ft(self.scale)

    def per_model_ft(self, length_ft: float | None) -> float:
        """Cars per foot of layout track."""
        if length_ft is None:
            return cars_per_real_ft(self.scale)
        return SCALE_RATIOS.get(self.scale, 87.1) / length_ft

    def for_owner(self, railroad: str | None, subdivision: str | None) -> float | None:
        """The car length (scale ft) for a railroad and subdivision; None
        for the scale default."""
        for key in ((railroad, subdivision), (railroad, None)):
            if key in self.by_owner:
                return self.by_owner[key]
        return None

    def for_note(self, note: ConventionNote) -> float | None:
        return self.for_owner(note.railroad, note.subdivision)

    def for_layer(self, layer: int | None) -> float | None:
        """The car length for a track layer; with no layer, the layout's
        one car length (None when the railroads differ or set none)."""
        if layer is None:
            return self.layout_ft
        return self.by_layer.get(layer)


def _car_length(note: ConventionNote) -> float | None:
    value = note.fields.get("car_length")
    return float(value) if _is_number(value) and value > 0 else None


def car_basis(layout: Layout, notes: list[ConventionNote] | None = None) -> CarBasis:
    """Each railroad's and subdivision's car length, and each track
    layer's, by the ownership rules of resolve_ownership()."""
    if notes is None:
        notes, _ = read_convention_notes(layout)
    basis = CarBasis(layout.scale or "HO")
    railroads = {n.id: n for n in notes if n.kind == "railroad"}
    for rr in railroads.values():
        if _car_length(rr) is not None:
            basis.by_owner[(rr.id, None)] = _car_length(rr)
    for sub in (n for n in notes if n.kind == "subdivision"):
        length = _car_length(sub)
        if length is None and sub.railroad in railroads:
            length = _car_length(railroads[sub.railroad])
        if length is not None:
            basis.by_owner[(sub.railroad, sub.id)] = length
    if not basis.by_owner:
        return basis
    # Each track layer as if a note sat on it, owned by the same rules.
    owners = [ConventionNote(n.note_id, n.layer, n.x, n.y, n.kind, n.id, n.fields)
              for n in notes if n.kind in ("railroad", "subdivision")]
    probes = [ConventionNote(-1 - idx, idx, 0.0, 0.0, "storage", f"layer{idx}")
              for idx in sorted(track_layers(layout))]
    resolve_ownership(layout, owners + probes)
    lengths = set()
    for probe in probes:
        length = basis.for_note(probe)
        if length is not None:
            basis.by_layer[probe.layer] = length
        lengths.add(length)
    if len(lengths) == 1:
        basis.layout_ft = lengths.pop()
    else:
        basis.mixed = True
    return basis


def track_cars(layout: Layout, inches: float, length_ft: float | None = None) -> int:
    """Whole cars on a length of track, as the capacity reports count, for
    cars of length_ft scale feet (None: the scale's default car). A
    thousandth of a car is allowed for rounding, so a track measured at
    29.9999 in for a planned 30 still holds its 5 HO cars."""
    per_ft = CarBasis(layout.scale or "HO").per_model_ft(length_ft)
    return int(inches / 12.0 * per_ft + 1e-3)


def _check_car_spots(layout: Layout, notes: list[ConventionNote],
                     snapped: dict[int, TrackObject], issues: list[Issue]) -> None:
    """v1.1: more car spots than the track holds. Industries and team
    tracks are checked with their default spots too; facilities and
    storage tracks only when the note gives car_spots."""
    basis = car_basis(layout, notes)
    for note in notes:
        if note.kind not in _DESTINATION_KINDS + ("facility", "storage"):
            continue
        spots = note.fields.get("car_spots")
        if not (isinstance(spots, int) and not isinstance(spots, bool) and spots > 0):
            if note.kind not in _DESTINATION_KINDS:
                continue
            spots = CAR_SPOTS_DEFAULT
        track = snapped.get(note.note_id)
        if track is None:
            continue
        track_id, length = note_usable_length(layout, note, track)
        if length is None:
            continue
        cars = track_cars(layout, length, basis.for_note(note))
        if spots > cars:
            given = "car_spots" in note.fields
            issue = _note_issue(
                "warning", "CAR_SPOTS_EXCEED_TRACK",
                f"{note.kind} {note.id}: {spots} car spots"
                f"{'' if given else ' (default)'}, its track holds {cars}",
                note, hint=f"Give \"car_spots\": {cars} or less, or lengthen the track.")
            issue.track_id = track_id
            issues.append(issue)


def sort_issues(issues: list[Issue]) -> list[Issue]:
    return sorted(issues, key=lambda i: (
        _SEVERITY_ORDER.index(i.severity), i.rule,
        i.note_id if i.note_id is not None else -1,
        i.layer if i.layer is not None else -1))


def check_conventions(layout: Layout) -> list[Issue]:
    """Every convention rule the layout breaks, errors first."""
    notes, issues = read_convention_notes(layout)
    location_kind = _check_ids(notes, issues)
    _check_references(notes, location_kind, issues)
    _check_yard_tracks(notes, location_kind, issues)
    _check_kind_fields(notes, issues)
    _check_house_tracks(notes, issues)
    _check_groups(layout, notes, issues)
    _check_passing_joins(layout, issues)
    snapped = _check_placement(layout, notes, issues)
    _check_car_spots(layout, notes, snapped, issues)
    from .mileposts import check_mileposts  # mileposts imports this module
    issues += check_mileposts(layout, notes, snapped)
    return sort_issues(issues)
