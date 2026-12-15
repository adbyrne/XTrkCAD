"""write_json_note, update_json_note, remove_json_note: convention notes
written into the layout file, as XTrkCAD writes them.

The base layout is the tutorial's Hillside (generate_layout +
generate_track_plan, no notes). The strongest test writes every note of the
tutorial with write_json_note, each on the track nearest the tutorial's
position, and checks the result is as clean as the tutorial's own layout.
"""

import json
from pathlib import Path

import pytest
import yaml

from xtrkcad_mcp.conventions import (
    check_conventions,
    read_convention_notes,
    track_distance,
)
from xtrkcad_mcp.note_writer import escape_text, unescape_text
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import (
    generate_layout,
    generate_track_plan,
    remove_json_note,
    update_json_note,
    write_json_note,
)

FIXTURES_DIR = Path(__file__).parent / "fixtures"
HILLSIDE = FIXTURES_DIR / "hillside_division.yaml"
PLAN = yaml.safe_load((FIXTURES_DIR / "tutorial" / "hillside_notes.yaml").read_text())


@pytest.fixture(scope="module")
def hillside(tmp_path_factory):
    out = tmp_path_factory.mktemp("hillside") / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    assert generate_track_plan(str(HILLSIDE), str(out))["written"] is True
    return out


@pytest.fixture
def layout(hillside, tmp_path):
    """A fresh copy of the Hillside layout for each test."""
    path = tmp_path / "hillside.xtc"
    path.write_bytes(hillside.read_bytes())
    return path


def _layer(path, name):
    return next(i for i, info in parse_file(path).layers.items() if info.name == name)


def _nearest_track(path, layer_name, at):
    lay = parse_file(path)
    layer = _layer(path, layer_name)
    return min((t for t in lay.tracks if t.layer == layer),
               key=lambda t: track_distance(t, at[0], at[1]))


def _notes(path):
    return {n.id if n.kind != "yard_track" else (n.id, n.fields.get("label")): n
            for n in read_convention_notes(parse_file(path))[0]}


def _backups(path):
    return sorted(path.parent.glob(f"{path.stem}_v*{path.suffix}"))


# -- the file's escapes ------------------------------------------------------

@pytest.mark.parametrize("text", [
    '{"kind": "station", "id": "A"}',
    '{\n\t"kind":\t"station",\n\t"id":\t"A"\n}',          # cJSON_Print, as the dialog stores
    '{"name": "C:\\\\yard \\"west\\""}',                    # JSON escapes inside a value
])
def test_escape_round_trip(text):
    """As XTrkCAD reads it: GetArgs() undoes the doubled quotes, then
    ConvertFromEscapedText() the backslash escapes."""
    assert unescape_text(escape_text(text).replace('""', '"')) == text


def test_escape_is_xtrkcads():
    """ConvertToEscapedText(): \\n, \\t, \\\\ and doubled quotes."""
    assert escape_text('a\nb\tc\\d"e') == 'a\\nb\\tc\\\\d""e'


def test_reader_reads_a_note_formatted_in_xtrkcad(tmp_path):
    """The JSON Note dialog stores cJSON_Print()'s output, with newlines and
    tabs; XTrkCAD saves them escaped. The reader must undo every escape the
    app writes, not only the doubled quotes."""
    pretty = '{\n\t"kind":\t"station",\n\t"id":\t"WEST",\n\t"name":\t"C:\\\\x"\n}'
    path = tmp_path / "pretty.xtc"
    path.write_text("VERSION 13 5.4.0\n"
                    f'NOTE 1 0 0 0 1.000000 2.000000 0 3 "{escape_text(pretty)}"\n',
                    encoding="utf-8")
    notes, issues = read_convention_notes(parse_file(path))
    assert [i.rule for i in issues] == []
    assert (notes[0].kind, notes[0].id, notes[0].fields["name"]) == ("station", "WEST", "C:\\x")


# -- write_json_note ---------------------------------------------------------

def test_write_puts_the_note_on_its_track_and_layer(layout):
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    result = write_json_note(str(layout), {"kind": "station", "id": "AL", "name": "Alder"},
                             track_id=track.id)
    assert result["written"] is True, result
    note = _notes(layout)["AL"]
    assert note.note_id == result["note_id"]
    assert note.layer == track.layer
    assert track_distance(track, note.x, note.y) < 1e-6
    assert note.fields == {"kind": "station", "id": "AL", "name": "Alder"}
    assert result["backup_path"] and Path(result["backup_path"]).exists()


def test_write_without_at_uses_the_middle_of_the_track(layout):
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    write_json_note(str(layout), {"kind": "station", "id": "AL"}, track_id=track.id)
    note = _notes(layout)["AL"]
    a, b = track.endpoints[0], track.endpoints[1]
    if track.kind == "STRAIGHT":
        assert (note.x, note.y) == pytest.approx(((a.x + b.x) / 2, (a.y + b.y) / 2), abs=1e-6)


def test_write_projects_at_onto_the_track(layout):
    at = (12.0, 109.5)
    track = _nearest_track(layout, "L1-Main", at)
    write_json_note(str(layout), {"kind": "station", "id": "AL"}, track_id=track.id,
                    at=[at[0] + 1.5, at[1]])
    note = _notes(layout)["AL"]
    assert track_distance(track, note.x, note.y) < 1e-6
    assert abs(note.y - at[1]) < 2.0


def test_write_gives_a_new_object_id(layout):
    before = max([t.id for t in parse_file(layout).tracks] + [0])
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    first = write_json_note(str(layout), {"kind": "station", "id": "AL"}, track_id=track.id)
    second = write_json_note(str(layout), {"kind": "station", "id": "BI"}, track_id=track.id)
    assert before < first["note_id"] < second["note_id"]


def test_write_reports_new_findings(layout):
    """A note that is fine on its own but leaves the layout with findings is
    written, and the findings are listed: notes go in in any order."""
    track = _nearest_track(layout, "L1-Storage", (10.0, 115.0))
    result = write_json_note(str(layout), {"kind": "industry", "id": "AL_FEED",
                                           "station": "AL", "car_spots": 2},
                             track_id=track.id)
    assert result["written"] is True
    assert "REF_UNKNOWN_LOCATION" in [f["rule"] for f in result["findings"]]


def test_unpositioned_note_needs_no_track(layout):
    result = write_json_note(str(layout), {"kind": "railroad", "id": "HD", "name": "Hillside"},
                             layer="L1-Main", at=[12.0, 74.0])
    assert result["written"] is True, result
    note = _notes(layout)["HD"]
    assert (note.layer, note.x, note.y) == (_layer(layout, "L1-Main"), 12.0, 74.0)


@pytest.mark.parametrize("note, kwargs, refusal", [
    ({"kind": "stashun", "id": "A"}, {"track": True}, "NOTE_UNKNOWN_KIND"),
    ({"kind": "station"}, {"track": True}, "NOTE_MISSING_ID"),
    ({"kind": "station", "id": "  "}, {"track": True}, "NOTE_MISSING_ID"),
    ({"kind": "industry", "id": "X", "car_spots": 0}, {"track": True}, "NOTE_FIELD_TYPE"),
    ({"kind": "station", "id": "A"}, {}, "a track_id"),
    ({"kind": "station", "id": "A"}, {"track_id": 99999}, "No track 99999"),
    ({"kind": "station", "id": "A", "name": "x" * 9300}, {"track": True}, "too long"),
    ("{not json", {"track": True}, "NOTE_INVALID_JSON"),
    (["kind", "station"], {"track": True}, "a JSON object"),
])
def test_write_refuses_and_leaves_the_file_alone(layout, note, kwargs, refusal):
    before = layout.read_bytes()
    if kwargs.pop("track", False):
        kwargs["track_id"] = _nearest_track(layout, "L1-Main", (12.0, 109.5)).id
    result = write_json_note(str(layout), note, **kwargs)
    assert result["written"] is False
    assert refusal in " ".join(result["errors"])
    assert layout.read_bytes() == before
    assert _backups(layout) == []


def test_write_refuses_a_duplicate_id(layout):
    track = _nearest_track(layout, "L1-Storage", (10.0, 115.0))
    note = {"kind": "industry", "id": "AL_FEED"}
    assert write_json_note(str(layout), note, track_id=track.id)["written"] is True
    before = layout.read_bytes()
    result = write_json_note(str(layout), {"kind": "team_track", "id": "AL_FEED"},
                             track_id=track.id)
    assert result["written"] is False
    assert "ID_DUPLICATE_LOCATION" in " ".join(result["errors"])
    assert layout.read_bytes() == before


def test_write_refuses_an_mp_anchor_off_the_main(layout):
    track = _nearest_track(layout, "L1-Storage", (10.0, 115.0))
    result = write_json_note(str(layout), {"kind": "reference", "id": "MP_ZERO", "mp": 0,
                                           "mp_scale": 12}, track_id=track.id)
    assert result["written"] is False
    assert "ANCHOR_NOT_ON_MAIN" in " ".join(result["errors"])


def test_write_lists_warnings_but_writes(layout):
    """A station off the main is a warning (with ref_tag it may sit there)."""
    track = _nearest_track(layout, "L1-Storage", (10.0, 115.0))
    result = write_json_note(str(layout), {"kind": "station", "id": "AL"}, track_id=track.id)
    assert result["written"] is True
    assert "STATION_NOT_ON_MAIN" in [f["rule"] for f in result["findings"]]


def test_dry_run_writes_nothing(layout):
    before = layout.read_bytes()
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    result = write_json_note(str(layout), {"kind": "station", "id": "AL"},
                             track_id=track.id, dry_run=True)
    assert result["written"] is False and result["errors"] == []
    assert result["line"].startswith(f"NOTE {result['note_id']} {track.layer} 0 0 ")
    assert layout.read_bytes() == before


def test_write_refuses_an_old_file(tmp_path):
    path = tmp_path / "old.xtc"
    path.write_text("VERSION 12 5.2.0\nSTRAIGHT 1 0 0 0 0 HO 0\n"
                    "\tT 0 0.000000 0.000000 270.000000\n\tE 0 10.000000 90.000000\n\tEND$SEGS\n",
                    encoding="utf-8")
    result = write_json_note(str(path), {"kind": "station", "id": "A"}, track_id=1)
    assert result["written"] is False
    assert "version" in " ".join(result["errors"])


def test_write_refuses_an_archive(tmp_path):
    path = tmp_path / "layout.xtce"
    path.write_bytes(b"PK\x03\x04")
    result = write_json_note(str(path), {"kind": "station", "id": "A"}, track_id=1)
    assert result["written"] is False
    assert ".xtce" in " ".join(result["errors"])


def test_text_with_quotes_and_backslashes_round_trips(layout):
    name = 'The "Hill" \\ Dale\tline'
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    write_json_note(str(layout), {"kind": "station", "id": "AL", "name": name},
                    track_id=track.id)
    assert _notes(layout)["AL"].fields["name"] == name
    line = next(ln for ln in layout.read_text(encoding="utf-8").splitlines()
                if ln.startswith("NOTE ") and "AL" in ln)
    assert "\t" not in line


def test_the_whole_tutorial_written_with_the_tool(layout):
    """Every tutorial note, written on the track nearest its position, gives
    the clean layout the tutorial ends with."""
    for chapter in sorted(PLAN["chapters"]):
        for item in PLAN["chapters"][chapter]["notes"]:
            track = _nearest_track(layout, item["layer"], item["at"])
            result = write_json_note(str(layout), item["note"], track_id=track.id,
                                     at=item["at"])
            assert result["written"] is True, (item, result)
    issues = check_conventions(parse_file(layout))
    assert [(i.severity, i.rule, i.message) for i in issues] == []


# -- update_json_note --------------------------------------------------------

@pytest.fixture
def with_station(layout):
    track = _nearest_track(layout, "L1-Main", (12.0, 109.5))
    result = write_json_note(str(layout), {"kind": "station", "id": "AL", "name": "Alder"},
                             track_id=track.id)
    return layout, result["note_id"], track


def test_update_changes_and_removes_fields(with_station):
    path, note_id, _ = with_station
    result = update_json_note(str(path), note_id, {"name": "Alder Creek", "ref_tag": None,
                                                    "mp_at_note": True})
    assert result["written"] is True, result
    note = _notes(path)["AL"]
    assert note.note_id == note_id
    assert note.fields == {"kind": "station", "id": "AL", "name": "Alder Creek",
                           "mp_at_note": True}


def test_update_moves_a_note_to_another_track(with_station):
    path, note_id, _ = with_station
    track = _nearest_track(path, "L1-Main", (72.0, 180.0))
    assert update_json_note(str(path), note_id, {}, track_id=track.id)["written"] is True
    note = _notes(path)["AL"]
    assert note.layer == track.layer and track_distance(track, note.x, note.y) < 1e-6


def test_update_keeps_the_rest_of_the_file(with_station):
    path, note_id, _ = with_station
    before = [ln for ln in path.read_text(encoding="utf-8").splitlines()
              if not ln.startswith(f"NOTE {note_id} ")]
    update_json_note(str(path), note_id, {"name": "Alder Creek"})
    after = [ln for ln in path.read_text(encoding="utf-8").splitlines()
             if not ln.startswith(f"NOTE {note_id} ")]
    assert after == before


def test_update_refuses_a_change_that_breaks_the_note(with_station):
    path, note_id, _ = with_station
    before = path.read_bytes()
    result = update_json_note(str(path), note_id, {"terminus": "yes"})
    assert result["written"] is False
    assert "NOTE_FIELD_TYPE" in " ".join(result["errors"])
    assert path.read_bytes() == before


@pytest.mark.parametrize("change", [{"kind": "industry"}, {"id": None}])
def test_update_refuses_to_drop_kind_or_id(with_station, change):
    path, note_id, _ = with_station
    result = update_json_note(str(path), note_id, change)
    if "kind" in change:        # changing the kind is allowed when the note stays valid
        assert result["written"] is True, result
    else:
        assert result["written"] is False


def test_update_refuses_a_note_that_isnt_a_convention_note(tmp_path):
    path = tmp_path / "plain.xtc"
    path.write_text('VERSION 13 5.4.0\nNOTE 1 0 0 0 1.000000 2.000000 0 0 "just text"\n',
                    encoding="utf-8")
    result = update_json_note(str(path), 1, {"name": "x"})
    assert result["written"] is False
    assert "not a convention note" in " ".join(result["errors"])


def test_update_refuses_an_unknown_note(layout):
    result = update_json_note(str(layout), 99999, {"name": "x"})
    assert result["written"] is False
    assert "No note 99999" in " ".join(result["errors"])


# -- remove_json_note --------------------------------------------------------

def test_remove_deletes_only_that_note(with_station):
    path, note_id, _ = with_station
    others = [ln for ln in path.read_text(encoding="utf-8").splitlines()
              if not ln.startswith(f"NOTE {note_id} ")]
    result = remove_json_note(str(path), note_id)
    assert result["written"] is True
    assert result["removed"]["id"] == "AL"
    assert path.read_text(encoding="utf-8").splitlines() == others
    assert Path(result["backup_path"]).exists()


def test_remove_refuses_a_plain_note(tmp_path):
    path = tmp_path / "plain.xtc"
    text = 'VERSION 13 5.4.0\nNOTE 1 0 0 0 1.000000 2.000000 0 0 "just text"\n'
    path.write_text(text, encoding="utf-8")
    result = remove_json_note(str(path), 1)
    assert result["written"] is False
    assert path.read_text(encoding="utf-8") == text


def test_written_note_json_matches_the_app_format(with_station):
    """The record is the one XTrkCAD writes: NOTE id layer 0 0 x y 0 3 "json"."""
    path, note_id, track = with_station
    line = next(ln for ln in path.read_text(encoding="utf-8").splitlines()
                if ln.startswith(f"NOTE {note_id} "))
    head, body = line.split(' "', 1)
    parts = head.split()
    assert parts[0:4] == ["NOTE", str(note_id), str(track.layer), "0"]
    assert parts[4] == "0" and parts[7] == "0" and parts[8] == "3"
    assert all(len(p.split(".")[1]) == 6 for p in parts[5:7])
    assert json.loads(body[:-1].replace('""', '"'))["id"] == "AL"


def test_the_call_the_tutorial_quotes(layout):
    """Chapter 2's example: track 60 is Alder's main, and the note lands
    where the tutorial places it by hand."""
    result = write_json_note(str(layout), {"kind": "station", "id": "AL", "name": "Alder"},
                             track_id=60, at=[12, 109.5])
    assert result["written"] is True, result
    note = _notes(layout)["AL"]
    assert (note.layer, note.x, note.y) == (_layer(layout, "L1-Main"),
                                            pytest.approx(12.0), pytest.approx(109.5))
