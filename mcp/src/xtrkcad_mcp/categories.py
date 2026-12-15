"""suggest_categories: a track category for every track of a layout whose
layers aren't by category (layers by area or by deck, main and spurs
together), so the convention check and the reports can tell them apart.

Everything comes from the track itself:

- **Main**: the longest way through the track network a train can run
  without reversing, each turnout passed on one of its routes. A turnout's
  routes come from its own P lines. Taking a route other than "Normal" costs
  DIVERGING_PENALTY, so the main leaves a turnout by its diverging route only
  where the line really goes that way, not to run through every yard track.
- **Passing**: off-main track that runs from the main back to it, its two
  ends close together along the main.
- **Connecting**: off-main track that runs from the main back to it far
  along the main, or loops back to one point (a reversing loop).
- **Staging** stands for the rest of the world, and only the user says
  where it is: dead-end tracks on a layer whose name says staging, and the
  main's own last tracks into them. Dead-end tracks side by side at an end
  of the main are a yard (storage) with a question: staging, or a yard?
- **Service**: a turntable and the tracks that end at it.
- **Storage**: every other dead-end track (spurs, yard tracks).

Track not connected to the main is left for the user. The result is a
proposal: ``apply_categories`` moves the tracks onto the L<n>-<Category>
layers add_track_layers makes.
"""

from __future__ import annotations

import heapq
import math
import re
import sys
from dataclasses import dataclass, field

from .models import Layout, TrackObject
from .suggest import _side_by_side

CATEGORIES = ("main", "passing", "connecting", "staging", "storage", "service")
LAYER_TYPE = {"main": "Main", "passing": "Passing", "connecting": "Connecting",
              "staging": "Staging", "storage": "Storage", "service": "Service"}
DIVERGING_PENALTY = 48.0     # layout inches charged for leaving a turnout off its Normal route
PASSING_SPAN = 2.0           # a passing track's ends are at most this times its length apart
PASSING_SLACK = 60.0         # ... plus this many inches, along the main
_EP_TOLERANCE = 0.02         # inches: a route's segment end on a turnout endpoint

_REASONS = {
    "main": "the longest way through the track a train can run without reversing",
    "passing": "joins the main at both ends, close together along it",
    "connecting": "joins the main at points far apart along it, or loops back to one",
    "staging": "dead-end track on a layer whose name says staging (the user's choice), "
               "and the main's tracks into it",
    "storage": "dead-end track off the main: spurs and yard tracks (a yard is storage; "
               "staging, the rest of the world, is only ever the user's choice)",
    "service": "a turntable and the tracks ending at it",
}


# -- turnout routes --------------------------------------------------------------------

def _segment_ends(tag: str, version: int, v: list[float]) -> list[tuple[float, float]]:
    """A track segment's two ends in the turnout's own coordinates
    (trkseg.c ReadSegs(): a version 3+ segment carries elevations)."""
    elev = version >= 3
    try:
        if tag == "S":
            return [(v[2], v[3]), (v[5], v[6])] if elev else [(v[2], v[3]), (v[4], v[5])]
        if tag == "C":
            r, cx, cy = abs(v[2]), v[3], v[4]
            a0, a1 = (v[6], v[7]) if elev else (v[5], v[6])

            def at(a: float) -> tuple[float, float]:
                return (cx + r * math.sin(math.radians(a)), cy + r * math.cos(math.radians(a)))
            return [at(a0), at(a0 + a1)]
    except IndexError:
        return []
    return []


def turnout_routes(track: TrackObject) -> list[tuple[str, list[tuple[int, int]]]]:
    """Each route of a turnout (its P lines, in order) as the pairs of its
    endpoints a train passes between. Empty when the record has no routes
    or their segments can't be placed."""
    extra = track.extra
    if "origin" not in extra or "paths" not in extra:
        return []
    (ox, oy), angle = extra["origin"], math.radians(extra.get("angle", 0.0))
    segments = extra.get("segments", [])

    def world(p: tuple[float, float]) -> tuple[float, float]:
        x, y = p
        return (ox + x * math.cos(angle) + y * math.sin(angle),
                oy - x * math.sin(angle) + y * math.cos(angle))

    def touched(number: int) -> set[int]:
        if not 0 < number <= len(segments):
            return set()
        out = set()
        for p in _segment_ends(*segments[number - 1]):
            wx, wy = world(p)
            out |= {i for i, ep in enumerate(track.endpoints)
                    if math.hypot(ep.x - wx, ep.y - wy) < _EP_TOLERANCE}
        return out

    routes = []
    for name, numbers in extra["paths"]:
        pairs, part = [], set()
        for number in [*numbers, 0]:
            if number == 0:
                if len(part) == 2:
                    a, b = sorted(part)
                    pairs.append((a, b))
                part = set()
            else:
                part |= touched(abs(number))
        routes.append((name, pairs))
    return routes


def is_turntable(track: TrackObject) -> bool:
    """A turntable, or a turntable or transfer table from a parameter file
    (a TURNOUT with more endpoints than any turnout has)."""
    return track.kind == "TURNTABLE" or (track.kind == "TURNOUT" and len(track.endpoints) > 4)


@dataclass
class _Net:
    """The track network: who joins whom, and which ways a train can pass
    through each track."""
    layout: Layout
    by_id: dict[int, TrackObject] = field(default_factory=dict)
    pairs: dict[int, list[tuple[int, int]]] = field(default_factory=dict)
    normal: dict[int, set[tuple[int, int]]] = field(default_factory=dict)

    def __post_init__(self) -> None:
        self.by_id = {t.id: t for t in self.layout.tracks}
        for t in self.layout.tracks:
            self.pairs[t.id] = self._pairs(t)

    def _pairs(self, t: TrackObject) -> list[tuple[int, int]]:
        n = len(t.endpoints)
        if is_turntable(t):
            return []
        if t.kind != "TURNOUT":
            return [(0, 1)] if n == 2 else []
        routes = turnout_routes(t)
        pairs = sorted({p for _, ps in routes for p in ps})
        covered = {i for p in pairs for i in p}
        if routes and routes[0][0].lower() == "normal" and routes[0][1]:
            self.normal[t.id] = set(routes[0][1])
        if len(covered) == n:
            return pairs
        if n == 3:      # no usable routes: an ordinary turnout, points at endpoint 0
            return [(0, 1), (0, 2)]
        return pairs

    def neighbour(self, tid: int, ep: int) -> tuple[int, int] | None:
        """The track and endpoint joined to endpoint ep of track tid."""
        nxt = self.by_id[tid].endpoints[ep].connected_to
        if nxt is None or nxt not in self.by_id:
            return None
        for i, e in enumerate(self.by_id[nxt].endpoints):
            if e.connected_to == tid:
                return nxt, i
        return None

    def exits(self, tid: int, entry: int) -> list[int]:
        out = []
        for a, b in self.pairs[tid]:
            if a == entry:
                out.append(b)
            elif b == entry:
                out.append(a)
        return out

    def diverging(self, tid: int, a: int, b: int) -> bool:
        normal = self.normal.get(tid)
        return normal is not None and (min(a, b), max(a, b)) not in normal

    def length(self, tid: int) -> float:
        return self.by_id[tid].length_model_inches()

    def component(self, start: int) -> set[int]:
        seen, stack = {start}, [start]
        while stack:
            tid = stack.pop()
            for ep in range(len(self.by_id[tid].endpoints)):
                nb = self.neighbour(tid, ep)
                if nb is not None and nb[0] not in seen:
                    seen.add(nb[0])
                    stack.append(nb[0])
        return seen


# -- the main --------------------------------------------------------------------------

def _longest_from(net: _Net, start: int, entry: int) -> tuple[float, list[int]]:
    """The best-scoring walk entering track start at endpoint entry: its
    length less DIVERGING_PENALTY for each diverging route. It never runs
    over a track twice. Memoised by (track, entry): on a loop that makes it
    an approximation, good enough to find the main."""
    memo: dict[tuple[int, int], tuple[float, list[int]]] = {}
    active: set[int] = set()        # the tracks of the walk so far

    def walk(tid: int, ent: int) -> tuple[float, list[int]]:
        key = (tid, ent)
        if key in memo:
            return memo[key]
        active.add(tid)
        best: tuple[float, list[int]] = (0.0, [])
        for ex in net.exits(tid, ent):
            nb = net.neighbour(tid, ex)
            if nb is None or nb[0] in active:
                continue
            score, ids = walk(*nb)
            if active & set(ids):
                continue
            if net.diverging(tid, ent, ex):
                score -= DIVERGING_PENALTY
            if score > best[0]:
                best = (score, ids)
        active.discard(tid)
        memo[key] = (net.length(tid) + best[0], [tid, *best[1]])
        return memo[key]

    limit = sys.getrecursionlimit()
    sys.setrecursionlimit(max(limit, 4 * len(net.by_id) + 1000))
    try:
        return walk(start, entry)
    finally:
        sys.setrecursionlimit(limit)


def find_main(net: _Net, tracks: set[int]) -> list[int]:
    """The main through the given connected tracks, in order."""
    starts = [(tid, i) for tid in tracks for i, ep in enumerate(net.by_id[tid].endpoints)
              if ep.connected_to is None and net.pairs[tid]]
    if not starts:      # a loop with nothing open: start on its longest track
        longest = max((t for t in tracks if net.pairs[t]), key=net.length, default=None)
        if longest is None:
            return []
        starts = [(longest, 0)]
    best: tuple[float, list[int]] = (-math.inf, [])
    for tid, ep in sorted(starts):
        score, ids = _longest_from(net, tid, ep)
        if len(set(ids)) == len(ids) and score > best[0]:
            best = (score, ids)
    return best[1]


# -- the rest --------------------------------------------------------------------------

@dataclass
class Proposal:
    category: dict[int, str] = field(default_factory=dict)
    main: list[int] = field(default_factory=list)
    by_hand: list[dict] = field(default_factory=list)
    questions: list[dict] = field(default_factory=list)
    staging_layers: set[str] = field(default_factory=set)   # the layers that made staging


def _groups(net: _Net, ids: set[int]) -> list[set[int]]:
    """Connected groups of the given tracks."""
    out, seen = [], set()
    for start in sorted(ids):
        if start in seen:
            continue
        group, stack = {start}, [start]
        seen.add(start)
        while stack:
            tid = stack.pop()
            for ep in range(len(net.by_id[tid].endpoints)):
                nb = net.neighbour(tid, ep)
                if nb is not None and nb[0] in ids and nb[0] not in seen:
                    seen.add(nb[0])
                    group.add(nb[0])
                    stack.append(nb[0])
        out.append(group)
    return out


def _service(net: _Net, tracks: set[int], main: set[int]) -> set[int]:
    """Turntables and the tracks running from them to the first turnout."""
    out = set()
    for tid in tracks:
        if not is_turntable(net.by_id[tid]):
            continue
        out.add(tid)
        stack = [tid]
        while stack:
            cur = stack.pop()
            for ep in range(len(net.by_id[cur].endpoints)):
                nb = net.neighbour(cur, ep)
                if nb is None or nb[0] in out or nb[0] in main:
                    continue
                if net.by_id[nb[0]].kind == "TURNOUT" or is_turntable(net.by_id[nb[0]]):
                    continue
                out.add(nb[0])
                stack.append(nb[0])
    return out


def _through(net: _Net, off: set[int], main: set[int]) -> set[int]:
    """The off-main tracks on a way from the main back to it: what is left
    when dead ends are cut back one track at a time."""
    left = set(off)
    changed = True
    while changed:
        changed = False
        for tid in sorted(left):
            joined = 0
            for ep in range(len(net.by_id[tid].endpoints)):
                nb = net.neighbour(tid, ep)
                if nb is not None and (nb[0] in left or nb[0] in main):
                    joined += 1
            if joined <= 1:
                left.discard(tid)
                changed = True
    return left


def _siding_in(net: _Net, group: set[int], main: set[int]) -> set[int]:
    """The passing track in a group that leaves the main and comes back to
    it: the shortest way through the group from one main switch to another.
    A group with more (a double-ended yard) keeps its other tracks as
    storage."""
    starts = [(tid, ep) for tid in group for ep in range(len(net.by_id[tid].endpoints))
              if (nb := net.neighbour(tid, ep)) is not None and nb[0] in main]
    best: tuple[float, list[int]] = (math.inf, [])
    for start, entry in starts:
        # Dijkstra over (track, entry endpoint), through the group's routes.
        dist = {(start, entry): net.length(start)}
        prev: dict[tuple[int, int], tuple[int, int]] = {}
        queue = [(net.length(start), start, entry)]
        while queue:
            d, tid, ent = heapq.heappop(queue)
            if d > dist.get((tid, ent), math.inf):
                continue
            for ex in net.exits(tid, ent):
                nb = net.neighbour(tid, ex)
                if nb is None:
                    continue
                if nb[0] in main:
                    if (tid != start or ex != entry) and d < best[0]:
                        path, key = [], (tid, ent)
                        while True:
                            path.append(key[0])
                            if key not in prev:
                                break
                            key = prev[key]
                        best = (d, path)
                    continue
                if nb[0] not in group:
                    continue
                nd = d + net.length(nb[0])
                if nd < dist.get(nb, math.inf):
                    dist[nb] = nd
                    prev[nb] = (tid, ent)
                    heapq.heappush(queue, (nd, *nb))
    return set(best[1]) if best[1] else set(group)


def _main_positions(net: _Net, main: list[int]) -> dict[int, float]:
    """Each main track's distance along the main, at its middle."""
    pos, run = {}, 0.0
    for tid in main:
        pos[tid] = run + net.length(tid) / 2
        run += net.length(tid)
    return pos


def _contacts(net: _Net, group: set[int], main: set[int]) -> list[int]:
    return [nb[0] for tid in group for ep in range(len(net.by_id[tid].endpoints))
            if (nb := net.neighbour(tid, ep)) is not None and nb[0] in main]


def _end_yards(net: _Net, main: list[int], dead: list[set[int]]) -> list[tuple[list[int], set[int]]]:
    """At each open end of the main: the dead-end groups side by side with
    the main's last tracks (the track the main ends on), as (the main
    tracks from the end to their innermost switch, the groups' tracks).
    Staging, or a yard at the end of the line: the track can't tell."""
    group_of = {tid: i for i, g in enumerate(dead) for tid in g}
    out = []
    for ordered in (main, main[::-1]):
        first = net.by_id[ordered[0]]
        if not any(ep.connected_to is None for ep in first.endpoints):
            continue
        tail = []       # the main's own last track, up to the first turnout
        for tid in ordered:
            if net.by_id[tid].kind == "TURNOUT":
                break
            tail.append(tid)
        yard = [net.by_id[t] for t in tail]
        if not yard:
            continue
        accepted: set[int] = set()
        innermost = -1
        reach = sum(net.length(t) for t in tail) + 60.0
        run = 0.0
        for idx, tid in enumerate(ordered):
            run += net.length(tid)
            if run > reach:
                break
            if net.by_id[tid].kind != "TURNOUT":
                continue
            for ep in range(len(net.by_id[tid].endpoints)):
                nb = net.neighbour(tid, ep)
                if nb is None or nb[0] not in group_of or group_of[nb[0]] in accepted:
                    continue
                group = [net.by_id[g] for g in dead[group_of[nb[0]]]
                         if net.by_id[g].kind != "TURNOUT" and len(net.by_id[g].endpoints) == 2]
                if any(_side_by_side(a, b) for a in group for b in yard):
                    accepted.add(group_of[nb[0]])
                    yard.extend(group)
                    innermost = idx
        if accepted:
            out.append((ordered[:innermost + 1], set().union(*(dead[i] for i in accepted))))
    return out


def propose(layout: Layout) -> Proposal:
    """A category for each track connected to the main (see the module
    docstring); the rest, by group, in by_hand."""
    net = _Net(layout)
    proposal = Proposal()
    tracks = [t.id for t in layout.tracks if t.endpoints or t.kind == "TURNTABLE"]
    if not tracks:
        return proposal
    components = sorted((net.component(t) for t in tracks), key=len, reverse=True)
    seen: set[int] = set()
    networks = []
    for comp in components:
        if not comp & seen:
            networks.append(comp)
            seen |= comp
    network = max(networks, key=lambda c: sum(net.length(t) for t in c))
    main = find_main(net, network)
    proposal.main = main
    main_set = set(main)
    category = {tid: "main" for tid in main}

    service = _service(net, network, main_set)
    category.update({tid: "service" for tid in service})
    off = network - main_set - service
    through = _through(net, off, main_set)
    pos = _main_positions(net, main)
    for group in _groups(net, through):
        contacts = _contacts(net, group, main_set)
        length = sum(net.length(t) for t in group)
        spots = sorted(pos[c] for c in contacts)
        passing = (len(set(contacts)) >= 2 and len(spots) >= 2
                   and spots[-1] - spots[0] <= PASSING_SPAN * length + PASSING_SLACK)
        if not passing:
            category.update({tid: "connecting" for tid in group})
            continue
        siding = _siding_in(net, group, main_set)
        category.update({tid: "passing" if tid in siding else "storage" for tid in group})

    dead = _groups(net, off - through)
    staging_layers = {idx: info.name for idx, info in layout.layers.items()
                      if "staging" in info.name.lower()}
    for group in dead:
        layers = {net.by_id[t].layer for t in group} & staging_layers.keys()
        category.update({tid: "staging" if layers else "storage" for tid in group})
        proposal.staging_layers.update(staging_layers[i] for i in layers)
    for main_end, yard in _end_yards(net, main, dead):
        if all(category[t] == "staging" for t in yard):
            category.update({tid: "staging" for tid in main_end})
            continue
        for tid in main_end:        # the yard track the main ends on
            if net.by_id[tid].kind == "TURNOUT":
                break
            category[tid] = "storage"
        proposal.questions.append({
            "track_ids": sorted(set(main_end) | yard),
            "main_end": main_end,
            "why": "tracks side by side at an end of the main: a yard at the end of the "
                   "line (proposed as storage), or staging, the rest of the world? "
                   "For staging, give these tracks overrides with \"staging\".",
        })
    proposal.category = category

    for other in networks:
        if other is network:
            continue
        ids = sorted(other)
        proposal.by_hand.append({
            "track_ids": ids,
            "length_in": round(sum(net.length(t) for t in ids), 1),
            "why": "not connected to the main line's track",
        })
    return proposal


# -- moving the tracks -----------------------------------------------------------------

_LEVEL = re.compile(r"^L(\d+)-", re.IGNORECASE)


def track_level(layout: Layout, track: TrackObject) -> int:
    """The level a track's layer name gives (L2-...), else 1."""
    info = layout.layers.get(track.layer)
    m = _LEVEL.match(info.name) if info is not None else None
    return int(m.group(1)) if m else 1


def target_layer_name(layout: Layout, track: TrackObject, category: str) -> str:
    return f"L{track_level(layout, track)}-{LAYER_TYPE[category]}"


_TRACK_HEADER = re.compile(r"^(?P<kw>[A-Z]+)(?P<s1>\s+)(?P<id>\d+)(?P<s2>\s+)(?P<layer>-?\d+)")


def move_tracks(lines: list[str], moves: dict[int, int]) -> tuple[list[str], int]:
    """The layout's lines with each track in moves on its new layer (track
    id -> layer index), and how many moved."""
    from .parser import TRACK_KINDS
    out, moved = [], 0
    for line in lines:
        m = _TRACK_HEADER.match(line)
        if m and m.group("kw") in TRACK_KINDS and int(m.group("id")) in moves:
            layer = moves[int(m.group("id"))]
            if int(m.group("layer")) != layer:
                line = f"{line[:m.start('layer')]}{layer}{line[m.end('layer'):]}"
                moved += 1
        out.append(line)
    return out, moved


_NOTE_HEADER = re.compile(r"^NOTE(?P<s1>\s+)(?P<id>\d+)(?P<s2>\s+)(?P<layer>-?\d+)")


def move_notes(lines: list[str], moves: dict[int, int]) -> tuple[list[str], int]:
    """The layout's lines with each note in moves (note id -> layer index)
    on its new layer, and how many moved."""
    out, moved = [], 0
    for line in lines:
        m = _NOTE_HEADER.match(line)
        if m and not line.startswith("NOTE MAIN") and int(m.group("id")) in moves:
            layer = moves[int(m.group("id"))]
            if int(m.group("layer")) != layer:
                line = f"{line[:m.start('layer')]}{layer}{line[m.end('layer'):]}"
                moved += 1
        out.append(line)
    return out, moved


def reasons() -> dict[str, str]:
    return dict(_REASONS)
