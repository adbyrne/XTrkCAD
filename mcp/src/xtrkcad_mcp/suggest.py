"""suggest_notes: candidate convention notes read from the track.

The topology says a good deal of what the notes record:

- a passing siding (passing track joining two main turnouts) is a station:
  a ``station`` note on the main between its switches (spec 4.3);
- an off-main storage track group with one dead end is a spur: an
  ``industry`` note on it, for the nearest station (spec 4.5);
- one with several dead ends is a yard: a ``yard_track`` note on each dead
  end (spec 4.7); on staging track, a ``staging`` location and its tracks;
- service track needs a ``facility`` note whose type only the user knows:
  it is listed, not suggested.

A track group that already has a note, or a siding with a station note
between its switches, is left out. Ids are placeholders (STATION_1, ...)
for the user to rename. Nothing is written unless asked: the candidates are
numbered, and ``write`` writes the chosen ones through write_note(), with
the same checks.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field

from .conventions import (
    _main_layers,
    layer_categories,
    read_convention_notes,
    snap_note,
    track_distance,
)
from .mileposts import _lines, _passing_sidings
from .models import Layout, TrackObject
from .note_writer import point_on_track

# Off-main track groups by category: what their dead ends suggest.
_SPUR_CATEGORIES = ("storage", "staging")
# How far (layout inches) a yard may be from a station to belong to it.
_YARD_STATION_REACH = 48.0
# Dead-end tracks this close side by side (layout inches) are one yard,
# even when they leave the main at different switches.
_YARD_SPACING = 3.5


@dataclass
class Candidate:
    kind: str
    reason: str
    track_id: int
    at: tuple[float, float]
    note: dict
    group: int | None = None        # the track group it came from

    def as_dict(self, number: int) -> dict:
        return {"number": number, "kind": self.kind, "reason": self.reason,
                "track_id": self.track_id, "at": [round(self.at[0], 2), round(self.at[1], 2)],
                "note": self.note}


@dataclass
class Suggestions:
    candidates: list[Candidate] = field(default_factory=list)
    by_hand: list[dict] = field(default_factory=list)
    skipped: list[dict] = field(default_factory=list)


def _components(layout: Layout, keep) -> list[list[TrackObject]]:
    """Connected groups of the tracks ``keep`` accepts."""
    by_id = {t.id: t for t in layout.tracks}
    seen: set[int] = set()
    groups = []
    for start in layout.tracks:
        if start.id in seen or not keep(start):
            continue
        group, stack = [], [start]
        seen.add(start.id)
        while stack:
            track = stack.pop()
            group.append(track)
            for ep in track.endpoints:
                nxt = by_id.get(ep.connected_to) if ep.connected_to is not None else None
                if nxt is not None and nxt.id not in seen and keep(nxt):
                    seen.add(nxt.id)
                    stack.append(nxt)
        groups.append(group)
    return groups


def _dead_ends(group: list[TrackObject]) -> list[TrackObject]:
    """The group's tracks with an open end, turnouts left out."""
    return [t for t in group if t.kind != "TURNOUT" and len(t.endpoints) >= 2
            and any(ep.connected_to is None for ep in t.endpoints)]


def _joins(layout: Layout, group: list[TrackObject], layers: set[int]) -> bool:
    """Whether the group connects to a track on the given layers."""
    by_id = {t.id: t for t in layout.tracks}
    ids = {t.id for t in group}
    for track in group:
        for ep in track.endpoints:
            nxt = by_id.get(ep.connected_to) if ep.connected_to is not None else None
            if nxt is not None and nxt.id not in ids and nxt.layer in layers:
                return True
    return False


def _side_by_side(a: TrackObject, b: TrackObject) -> bool:
    """Whether two tracks run side by side: most of the shorter one lies
    within _YARD_SPACING of the other (not end to end on one line)."""
    short, other = sorted((a, b), key=lambda t: t.length_model_inches())
    points = [point_on_track(short, p) for p in _samples(short)]
    near = sum(1 for p in points if track_distance(other, *p) <= _YARD_SPACING)
    return near >= 0.6 * len(points)


def _samples(track: TrackObject, n: int = 9) -> list[tuple[float, float]]:
    eps = track.endpoints
    (x0, y0), (x1, y1) = (eps[0].x, eps[0].y), (eps[1].x, eps[1].y)
    return [(x0 + (x1 - x0) * (k + 0.5) / n, y0 + (y1 - y0) * (k + 0.5) / n) for k in range(n)]


def _merge_yards(groups: list[list[TrackObject]], cats: dict) -> list[list[TrackObject]]:
    """Join groups of one category whose dead-end tracks run side by side."""
    parent = list(range(len(groups)))

    def find(i: int) -> int:
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    ends = [_dead_ends(g) for g in groups]
    for i in range(len(groups)):
        for j in range(i + 1, len(groups)):
            if cats.get(groups[i][0].layer) != cats.get(groups[j][0].layer):
                continue
            if any(_side_by_side(a, b) for a in ends[i] for b in ends[j]):
                parent[find(i)] = find(j)
    merged: dict[int, list[TrackObject]] = {}
    for i, g in enumerate(groups):
        merged.setdefault(find(i), []).extend(g)
    return list(merged.values())


def _station_between(stations: list, a: tuple, b: tuple) -> bool:
    """A station note on the main between two switch points."""
    ax, ay = a
    dx, dy = b[0] - ax, b[1] - ay
    length_sq = dx * dx + dy * dy
    if length_sq < 1e-9:
        return False
    reach = max(12.0, 0.25 * math.sqrt(length_sq))
    for note in stations:
        t = ((note.x - ax) * dx + (note.y - ay) * dy) / length_sq
        if -0.1 <= t <= 1.1:
            px, py = ax + t * dx, ay + t * dy
            if math.hypot(note.x - px, note.y - py) <= reach:
                return True
    return False


def _nearest(points: list[tuple[str, float, float]], x: float, y: float
             ) -> tuple[str | None, float]:
    best, best_d = None, math.inf
    for ident, px, py in points:
        d = math.hypot(px - x, py - y)
        if d < best_d:
            best, best_d = ident, d
    return best, best_d


def suggest(layout: Layout) -> Suggestions:
    result = Suggestions()
    notes, _ = read_convention_notes(layout)
    cats = layer_categories(layout)
    main = _main_layers(layout)
    passing = {idx for idx, (cat, _) in cats.items() if cat == "passing"}
    # Which track each existing note sits on.
    noted_tracks: set[int] = set()
    for note in notes:
        track, _ = snap_note(layout, note)
        if track is not None:
            noted_tracks.add(track.id)
    stations = [n for n in notes if n.kind == "station"]
    station_points = [(n.id, n.x, n.y) for n in stations]

    # Stations at passing sidings.
    number = 0
    seen_pairs: set[tuple[int, int]] = set()
    for line in _lines(layout, notes):
        for pair in _passing_sidings(layout, line):
            key = tuple(sorted(t.id for t in pair))
            if key in seen_pairs:
                continue
            seen_pairs.add(key)
            a = (pair[0].endpoints[0].x, pair[0].endpoints[0].y)
            b = (pair[1].endpoints[0].x, pair[1].endpoints[0].y)
            if _station_between(stations, a, b):
                result.skipped.append({"what": f"siding between turnouts {key[0]} and {key[1]}",
                                       "why": "a station note is already there"})
                continue
            mid = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
            track = min((t for t in layout.tracks if t.layer in main and t.kind != "TURNOUT"),
                        key=lambda t: track_distance(t, *mid), default=None)
            if track is None:
                continue
            number += 1
            ident = f"STATION_{number}"
            at = point_on_track(track, mid)
            result.candidates.append(Candidate(
                "station", f"passing siding between turnouts {key[0]} and {key[1]}",
                track.id, at, {"kind": "station", "id": ident, "name": ident}))
            station_points.append((ident, *at))

    # Spurs, yards and staging off the main.
    def off_main(t: TrackObject) -> bool:
        return t.layer not in main and t.layer not in passing and cats.get(
            t.layer, ("",))[0] in (*_SPUR_CATEGORIES, "service")

    industry_n = yard_n = staging_n = 0
    groups = [g for g in _components(layout, off_main) if _joins(layout, g, main | passing)]
    for group_index, group in enumerate(_merge_yards(groups, cats)):
        category = cats.get(group[0].layer, ("",))[0]
        ids = sorted(t.id for t in group)
        if noted_tracks & set(ids):
            result.skipped.append({"what": f"{category} tracks {ids[0]}..{ids[-1]}",
                                   "why": "a note is already on them"})
            continue
        ends = _dead_ends(group)
        if category == "service":
            track = ends[0] if ends else group[0]
            result.by_hand.append({
                "track_id": track.id,
                "at": [round(c, 2) for c in point_on_track(track)],
                "what": "service track: add a facility note with its type "
                        "(ice, engine_service, turntable, fuel, water, sand, coal, ash, "
                        "scale, car_repair) and location"})
            continue
        if not ends:
            continue
        ends.sort(key=lambda t: (point_on_track(t)[0], point_on_track(t)[1]))
        if category == "staging":
            staging_n += 1
            ident = f"STAGING_{staging_n}"
            first = ends[0]
            result.candidates.append(Candidate(
                "staging", "staging tracks", first.id, point_on_track(first),
                {"kind": "staging", "id": ident, "name": ident}, group_index))
            for k, track in enumerate(ends, 1):
                result.candidates.append(Candidate(
                    "yard_track", f"staging track {k} of {len(ends)}", track.id,
                    point_on_track(track),
                    {"kind": "yard_track", "id": ident, "label": f"Track {k}",
                     "function": "staging"}, group_index))
            continue
        if len(ends) == 1:
            industry_n += 1
            at = point_on_track(ends[0])
            station, _ = _nearest(station_points, *at)
            note = {"kind": "industry", "id": f"INDUSTRY_{industry_n}"}
            if station:
                note["station"] = station
            result.candidates.append(Candidate(
                "industry", "spur with one dead end (or a team_track)", ends[0].id, at,
                note, group_index))
            continue
        yard_n += 1
        cx = sum(point_on_track(t)[0] for t in ends) / len(ends)
        cy = sum(point_on_track(t)[1] for t in ends) / len(ends)
        station, dist = _nearest(station_points, cx, cy)
        ident = station if station and dist <= _YARD_STATION_REACH else f"YARD_{yard_n}"
        whose = ("" if ident == station else
                 "; give it its station's id (a terminus yard needs its own station note)")
        for k, track in enumerate(ends, 1):
            result.candidates.append(Candidate(
                "yard_track", f"yard track {k} of {len(ends)}: set its function{whose}",
                track.id,
                point_on_track(track),
                {"kind": "yard_track", "id": ident, "label": f"Track {k}",
                 "function": "classification"}, group_index))
    return result


_LOCATION_KINDS = ("station", "staging")


def apply_edits(candidates: list[Candidate], edits: dict) -> list[dict]:
    """Each candidate's note with the user's edits ({number: {field:
    value}}, a None value removes the field). A renamed station or staging
    id carries over to the candidates that refer to it."""
    notes = [dict(c.note) for c in candidates]
    renames: dict[str, str] = {}
    for key, changes in (edits or {}).items():
        n = int(key)
        if not 1 <= n <= len(notes) or not isinstance(changes, dict):
            raise ValueError(f"No candidate {key}")
        old_id = notes[n - 1].get("id")
        for field_name, value in changes.items():
            if value is None:
                notes[n - 1].pop(field_name, None)
            else:
                notes[n - 1][field_name] = value
        new_id = notes[n - 1].get("id")
        if candidates[n - 1].kind in _LOCATION_KINDS and new_id != old_id:
            renames[old_id] = new_id
    user_ids = {int(k) for k, ch in (edits or {}).items() if isinstance(ch, dict) and "id" in ch}
    for i, note in enumerate(notes, 1):
        if note.get("station") in renames:
            note["station"] = renames[note["station"]]
        if note.get("kind") == "yard_track" and i not in user_ids and note.get("id") in renames:
            note["id"] = renames[note["id"]]
    return notes
