"""suggest_notes: candidate notes from the track, written when chosen.

The Hillside layout without notes must give the tutorial's own notes: its
stations at the passing sidings, its industries and team track on the
spurs, its yard tracks; each on the track the tutorial puts it on.
"""

from pathlib import Path

import pytest
import yaml

from xtrkcad_mcp.conventions import read_convention_notes, track_distance
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import (
    generate_layout,
    generate_track_plan,
    suggest_notes,
    write_json_note,
)

FIXTURES_DIR = Path(__file__).parent / "fixtures"
HILLSIDE = FIXTURES_DIR / "hillside_division.yaml"
PLAN = yaml.safe_load((FIXTURES_DIR / "tutorial" / "hillside_notes.yaml").read_text())


@pytest.fixture(scope="module")
def hillside(tmp_path_factory):
    out = tmp_path_factory.mktemp("suggest") / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    assert generate_track_plan(str(HILLSIDE), str(out))["written"] is True
    return out


@pytest.fixture
def layout(hillside, tmp_path):
    path = tmp_path / "hillside.xtc"
    path.write_bytes(hillside.read_bytes())
    return path


def _tutorial_track(path, kind, **match):
    """The track the tutorial puts its note of that kind (and fields) on."""
    lay = parse_file(path)
    for chapter in PLAN["chapters"].values():
        for item in chapter["notes"]:
            note = item["note"]
            if note["kind"] == kind and all(note.get(k) == v for k, v in match.items()):
                layer = next(i for i, x in lay.layers.items() if x.name == item["layer"])
                return min((t for t in lay.tracks if t.layer == layer),
                           key=lambda t: track_distance(t, *item["at"])).id
    raise LookupError((kind, match))


def _by_kind(result, kind):
    return [c for c in result["candidates"] if c["kind"] == kind]


def test_stations_at_the_passing_sidings(layout):
    result = suggest_notes(str(layout))
    tracks = {c["track_id"] for c in _by_kind(result, "station")}
    assert tracks == {_tutorial_track(layout, "station", id=s) for s in ("AL", "BI")} | {
        _tutorial_track(layout, "station", id="CE")}


def test_industries_and_team_track_on_the_spurs(layout):
    result = suggest_notes(str(layout))
    tracks = {c["track_id"] for c in _by_kind(result, "industry")}
    assert tracks == {_tutorial_track(layout, "industry", id="AL_FEED"),
                      _tutorial_track(layout, "team_track", id="AL_TEAM"),
                      _tutorial_track(layout, "industry", id="BI_LUMBER")}


def test_the_yard_is_one_yard_of_three_tracks(layout):
    """Hillside yard track 1 leaves the main by itself, tracks 2 and 3 by
    their own ladder: side by side, they are still one yard."""
    result = suggest_notes(str(layout))
    yard = _by_kind(result, "yard_track")
    assert [c["note"]["label"] for c in yard] == ["Track 1", "Track 2", "Track 3"]
    assert len({c["note"]["id"] for c in yard}) == 1
    assert {c["track_id"] for c in yard} == {
        _tutorial_track(layout, "yard_track", label=f"Track {k}") for k in (1, 2, 3)}


def test_service_track_is_left_to_the_user(layout):
    result = suggest_notes(str(layout))
    assert [h["track_id"] for h in result["by_hand"]] == [
        _tutorial_track(layout, "facility", id="CE_COAL")]


def test_industries_name_the_nearest_station(layout):
    result = suggest_notes(str(layout))
    stations = {c["track_id"]: c["note"]["id"] for c in _by_kind(result, "station")}
    alder = stations[_tutorial_track(layout, "station", id="AL")]
    feed = next(c for c in _by_kind(result, "industry")
                if c["track_id"] == _tutorial_track(layout, "industry", id="AL_FEED"))
    assert feed["note"]["station"] == alder


def test_suggesting_writes_nothing(layout):
    before = layout.read_bytes()
    suggest_notes(str(layout))
    assert layout.read_bytes() == before
    assert list(layout.parent.glob("hillside_v*.xtc")) == []


def test_noted_track_is_left_out(layout):
    for item in PLAN["chapters"][5]["notes"]:
        track = _tutorial_track(layout, item["note"]["kind"], id=item["note"]["id"])
        assert write_json_note(str(layout), item["note"], track_id=track,
                               at=item["at"])["written"] is True
    result = suggest_notes(str(layout))
    assert _by_kind(result, "station") == []
    assert len(result["skipped"]) >= 3


def test_write_chosen_candidates_with_renames(layout):
    result = suggest_notes(str(layout))
    alder = next(c["number"] for c in _by_kind(result, "station")
                 if c["track_id"] == _tutorial_track(layout, "station", id="AL"))
    feed = next(c["number"] for c in _by_kind(result, "industry")
                if c["track_id"] == _tutorial_track(layout, "industry", id="AL_FEED"))
    result = suggest_notes(str(layout), write=[alder, feed],
                           edits={str(alder): {"id": "AL", "name": "Alder"},
                                  str(feed): {"id": "AL_FEED", "car_spots": 2}})
    assert sorted(result["written"]) == sorted([alder, feed]) and result["refused"] == {}
    notes = {n.id: n for n in read_convention_notes(parse_file(layout))[0]}
    assert notes["AL"].fields == {"kind": "station", "id": "AL", "name": "Alder"}
    assert notes["AL_FEED"].fields["station"] == "AL"      # the rename carried over
    assert len(list(layout.parent.glob("hillside_v*.xtc"))) == 1     # one save, one backup


def test_a_refused_candidate_doesnt_stop_the_rest(layout):
    result = suggest_notes(str(layout))
    numbers = [c["number"] for c in _by_kind(result, "industry")]
    result = suggest_notes(str(layout), write=numbers,
                           edits={str(numbers[0]): {"car_spots": 0}})
    assert list(result["refused"]) == [str(numbers[0])]
    assert "NOTE_FIELD_TYPE" in result["refused"][str(numbers[0])][0]
    assert sorted(result["written"]) == sorted(numbers[1:])


def test_write_every_candidate(layout):
    result = suggest_notes(str(layout))
    every = [c["number"] for c in result["candidates"]]
    result = suggest_notes(str(layout), write=every)
    assert sorted(result["written"]) == every and result["refused"] == {}
    assert suggest_notes(str(layout))["candidates"] == []
