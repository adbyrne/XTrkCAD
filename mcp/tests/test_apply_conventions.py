"""apply_conventions: v0 text-prefix notes and old fields upgraded to v1."""

from pathlib import Path

import pytest

from xtrkcad_mcp.apply_conventions import convert_text
from xtrkcad_mcp.conventions import read_convention_notes
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import apply_conventions, generate_layout, generate_track_plan

FIXTURES_DIR = Path(__file__).parent / "fixtures"
HILLSIDE = FIXTURES_DIR / "hillside_division.yaml"


@pytest.mark.parametrize("text, note", [
    ("STATION: AL", {"kind": "station", "id": "AL"}),
    ("STATION: HY !TERM @MP_ZERO",
     {"kind": "station", "id": "HY", "terminus": True, "ref_tag": "MP_ZERO"}),
    ("INDUSTRY: AL_FEED Alder Feed Mill @AL",
     {"kind": "industry", "id": "AL_FEED", "name": "Alder Feed Mill", "station": "AL"}),
    ("INDUSTRY: KIEL", {"kind": "industry", "id": "KIEL"}),
    ("STORAGE: WP_COAL Coal trestle", {"kind": "storage", "id": "WP_COAL", "name": "Coal trestle"}),
    ("REFERENCE: MC_EXIT", {"kind": "reference", "id": "MC_EXIT"}),
    ("REFERENCE: MP_ZERO mp_scale=12",
     {"kind": "reference", "id": "MP_ZERO", "mp_scale": 12, "mp": 0, "mp_unit": "in"}),
    ("REFERENCE: MP_ZERO",
     {"kind": "reference", "id": "MP_ZERO", "mp": 0, "mp_scale": 12, "mp_unit": "in"}),
    ("Yard_TRACK: WP Interchange West",
     {"kind": "yard_track", "id": "WP", "label": "Interchange West"}),
    ("YARD_TRACK: QM1 Coke", {"kind": "yard_track", "id": "QM1", "label": "Coke"}),
    ("HOUSE_TRACK: BB", {"kind": "house_track", "id": "BB"}),
    ("  station: lc  ", {"kind": "station", "id": "lc"}),
])
def test_text_notes_convert(text, note):
    assert convert_text(text)[0] == note


def test_switchback_flag():
    note, _, swb = convert_text("STATION: MC !SWB @MC_EXIT")
    assert note == {"kind": "station", "id": "MC", "ref_tag": "MC_EXIT"} and swb is True


@pytest.mark.parametrize("text", ["Just a note", "YARD_TRACK: WP", "STATION:"])
def test_not_converted(text):
    assert convert_text(text)[0] is None


# -- Hillside with v0 text notes ---------------------------------------------

TEXT_NOTES = [   # (layer, x, y, text)
    ("L1-Main", 12.0, 67.9, "REFERENCE: MP_ZERO mp_scale=12"),
    ("L1-Storage", 12.0, 30.0, "STATION: HY !TERM @MP_ZERO"),
    ("L1-Main", 12.0, 109.5, "STATION: AL"),
    ("L1-Main", 72.0, 180.0, "STATION: BI"),
    ("L1-Main", 132.0, 114.0, "STATION: CE !TERM"),
    ("L1-Storage", 10.0, 115.0, "INDUSTRY: AL_FEED Alder Feed Mill @AL"),
    ("L1-Storage", 12.0, 20.0, "Yard_TRACK: HY Track 1"),
    ("L1-Service", 134.0, 106.0, "STORAGE: CE_COAL Cedar coal trestle"),
    ("L1-Main", 40.0, 40.0, "A plain note, not ours"),
]


@pytest.fixture(scope="module")
def hillside(tmp_path_factory):
    out = tmp_path_factory.mktemp("apply") / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    assert generate_track_plan(str(HILLSIDE), str(out))["written"] is True
    layers = {info.name: idx for idx, info in parse_file(out).layers.items()}
    lines = [f'NOTE {900 + i} {layers[layer]} 0 0 {x:.6f} {y:.6f} 0 0 "{text}"'
             for i, (layer, x, y, text) in enumerate(TEXT_NOTES)]
    out.write_text(out.read_text(encoding="utf-8") + "\n".join(lines) + "\n", encoding="utf-8")
    return out


@pytest.fixture
def layout(hillside, tmp_path):
    path = tmp_path / "hillside.xtc"
    path.write_bytes(hillside.read_bytes())
    return path


def _notes(path):
    return {n.note_id: n for n in read_convention_notes(parse_file(path))[0]}


def test_dry_run_changes_nothing(layout):
    before = layout.read_bytes()
    result = apply_conventions(str(layout))
    assert result["written"] is False
    assert len(result["changes"]) == 7
    assert layout.read_bytes() == before
    assert list(layout.parent.glob("hillside_v*.xtc")) == []


def test_notes_are_upgraded_in_place(layout):
    raw = {n.id: n for n in parse_file(layout).notes}
    result = apply_conventions(str(layout), dry_run=False)
    assert result["written"] is True and Path(result["backup_path"]).exists()
    notes = _notes(layout)
    for nid in range(900, 907):
        assert (notes[nid].layer, notes[nid].x, notes[nid].y) == (
            raw[nid].layer, raw[nid].x, raw[nid].y)
    assert notes[901].fields == {"kind": "station", "id": "HY", "terminus": True,
                                 "ref_tag": "MP_ZERO"}
    assert notes[906].fields == {"kind": "yard_track", "id": "HY", "label": "Track 1"}
    after = {n.id: n for n in parse_file(layout).notes}
    assert after[908].op == 0 and after[908].text == "A plain note, not ours"


def test_a_facility_is_left_for_the_user(layout):
    result = apply_conventions(str(layout), dry_run=False)
    held = {f["note_id"]: f["why"] for f in result["for_user"]}
    assert list(held) == [907]
    assert "service track" in held[907] and "'coal'" in held[907]
    assert parse_file(layout).notes[7].op == 0          # unchanged


def test_findings_after_the_upgrade(layout):
    """The check after the upgrade: the facility still a text note, the yard
    track without a function."""
    rules = {f["rule"] for f in apply_conventions(str(layout))["findings"]}
    assert {"NOTE_TEXT_PREFIX", "YARD_TRACK_NO_FUNCTION"} <= rules
    assert not {"NOTE_INVALID_JSON", "NOTE_FIELD_TYPE", "ID_DUPLICATE"} & rules


def test_running_again_changes_nothing(layout):
    apply_conventions(str(layout), dry_run=False)
    before = layout.read_bytes()
    result = apply_conventions(str(layout), dry_run=False)
    assert result["written"] is False and result["changes"] == []
    assert layout.read_bytes() == before


# -- switchbacks -------------------------------------------------------------

def _switchback_layout(path, station_note):
    """A zigzag: main track 1 comes in to turnout 2's straight leg, the main
    leaves again by its diverging leg (track 4), and its points lead onto the
    tail (track 3, storage)."""
    path.write_text(f"""VERSION 13 5.4.0
TITLE1 Switchback
SCALE HO
LAYERS 0 1 0 0 0 0 0 0 0 "L1-Main"
LAYERS 1 1 0 0 0 0 0 0 0 "L1-Storage"
LAYERS CURRENT 0
LAYERGROUP DEFINE 0 "Mainline"
LAYERGROUP MEMBERS 0 "1"
LAYERGROUP DEFINE 1 "Storage"
LAYERGROUP MEMBERS 1 "2"
{station_note}
STRAIGHT 1 0 0 0 0 HO 0
\tE 0.000000 0.000000 270.000000
\tT 2 24.000000 0.000000 90.000000
\tEND$SEGS
TURNOUT 2 0 0 0 0 HO 0 0.000000 0.000000 0 0.000000 "Peco\tLeft #6"
\tT 3 36.000000 0.000000 90.000000
\tT 1 24.000000 0.000000 270.000000
\tT 4 24.000000 4.000000 280.000000
\tEND$SEGS
STRAIGHT 3 1 0 0 0 HO 0
\tT 2 36.000000 0.000000 270.000000
\tE 60.000000 0.000000 90.000000
\tEND$SEGS
STRAIGHT 4 0 0 0 0 HO 0
\tT 2 24.000000 4.000000 100.000000
\tE 0.000000 8.000000 280.000000
\tEND$SEGS
""", encoding="utf-8")
    return path


@pytest.mark.parametrize("station_note", [
    'NOTE 10 0 0 0 12.000000 0.000000 0 0 "STATION: SW !SWB"',
    ('NOTE 10 0 0 0 12.000000 0.000000 0 3 '
     '"{""kind"": ""station"", ""id"": ""SW"", ""switchback"": true}"'),
])
def test_switchback_note_goes_on_the_tail(tmp_path, station_note):
    path = _switchback_layout(tmp_path / "swb.xtc", station_note)
    result = apply_conventions(str(path), dry_run=False)
    assert [(a["note"], a["track_id"]) for a in result["added"]] == [
        ({"kind": "switchback", "id": "SW_SWB", "serves": "SW"}, 3)]
    notes = {n.kind: n for n in read_convention_notes(parse_file(path))[0]}
    assert notes["station"].fields == {"kind": "station", "id": "SW"}
    assert notes["switchback"].layer == 1
    assert 36.0 <= notes["switchback"].x <= 60.0 and notes["switchback"].y == pytest.approx(0)
    assert not [f for f in result["findings"] if f["rule"].startswith("SWITCHBACK")]


def test_switchback_without_a_tail_is_left_for_the_user(tmp_path):
    path = _switchback_layout(tmp_path / "swb.xtc",
                              'NOTE 10 0 0 0 200.000000 0.000000 0 0 "STATION: SW !SWB"')
    result = apply_conventions(str(path))
    assert result["added"] == []
    assert "no main switch" in result["for_user"][0]["why"]


def test_tails_names_the_tail(tmp_path):
    path = _switchback_layout(tmp_path / "swb.xtc",
                              'NOTE 10 0 0 0 200.000000 0.000000 0 0 "STATION: SW !SWB"')
    result = apply_conventions(str(path), tails={"SW": 3})
    assert [a["track_id"] for a in result["added"]] == [3]


def test_old_files_are_refused(tmp_path):
    path = tmp_path / "old.xtc"
    path.write_text('VERSION 12 5.2.0\nNOTE 1 0 0 0 0.000000 0.000000 0 0 "STATION: A"\n',
                    encoding="utf-8")
    result = apply_conventions(str(path), dry_run=False)
    assert result["written"] is False and "older than 13" in result["errors"][0]


def test_the_tutorial_table():
    """Chapter 14's table of conversions is what the tool does."""
    import json
    import re
    text = (Path(__file__).parents[1] / "docs" / "operating-conventions-tutorial.md").read_text(
        encoding="utf-8")
    chapter = text[text.index("## 14."):text.index("## Appendix")]
    rows = re.findall(r"^\| `([^`]+)` \| `(\{.*\})` \|$", chapter, re.MULTILINE)
    assert len(rows) == 4
    for v0, v1 in rows:
        assert convert_text(v0)[0] == json.loads(v1), v0
