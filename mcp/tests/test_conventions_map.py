"""write_conventions_map: the layout's track by category, its convention
notes labelled and the check's findings marked, as an SVG."""

import xml.etree.ElementTree as ET
from pathlib import Path

import pytest
import yaml

from xtrkcad_mcp.conventions import check_conventions, track_distance
from xtrkcad_mcp.conventions_map import CATEGORY_COLORS
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import (
    generate_layout,
    generate_track_plan,
    write_conventions_map,
    write_json_note,
)

FIXTURES_DIR = Path(__file__).parent / "fixtures"
HILLSIDE = FIXTURES_DIR / "hillside_division.yaml"
PLAN = yaml.safe_load((FIXTURES_DIR / "tutorial" / "hillside_notes.yaml").read_text())
SVG = "{http://www.w3.org/2000/svg}"


def _write(path, layer_name, at, note):
    lay = parse_file(path)
    layer = next(i for i, x in lay.layers.items() if x.name == layer_name)
    track = min((t for t in lay.tracks if t.layer == layer),
                key=lambda t: track_distance(t, at[0], at[1]))
    result = write_json_note(str(path), note, track_id=track.id, at=at)
    assert result["written"], result
    return result["note_id"]


@pytest.fixture(scope="module")
def hillside(tmp_path_factory):
    """Hillside after the tutorial's chapter 5 (MP zero and the stations),
    plus an industry whose station doesn't exist: one error."""
    out = tmp_path_factory.mktemp("map") / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    assert generate_track_plan(str(HILLSIDE), str(out))["written"] is True
    for chapter in (4, 5):
        for item in PLAN["chapters"][chapter]["notes"]:
            _write(out, item["layer"], item["at"], item["note"])
    _write(out, "L1-Storage", [10.0, 115.0], {"kind": "industry", "id": "AL_FEED",
                                             "station": "XX"})
    for f in out.parent.glob("hillside_v*.xtc"):
        f.unlink()
    return out


def _texts(root):
    return [t.text for t in root.iter(f"{SVG}text")]


def test_map_is_an_svg_beside_the_layout(hillside):
    result = write_conventions_map(str(hillside))
    out = Path(result["output_path"])
    assert out == hillside.parent / "hillside_conventions_map.svg"
    root = ET.parse(out).getroot()
    assert root.tag == f"{SVG}svg"


def test_every_note_is_labelled(hillside, tmp_path):
    result = write_conventions_map(str(hillside), str(tmp_path / "map.svg"))
    texts = _texts(ET.parse(tmp_path / "map.svg").getroot())
    for label in ("MP_ZERO", "HY", "AL", "BI", "CE", "AL_FEED"):
        assert any(t and label in t.split() for t in texts), label
    assert result["notes"] == 7


def test_every_finding_is_marked_and_listed(hillside, tmp_path):
    issues = check_conventions(parse_file(hillside))
    result = write_conventions_map(str(hillside), str(tmp_path / "map.svg"))
    root = ET.parse(tmp_path / "map.svg").getroot()
    text = " ".join(t for t in _texts(root) if t)
    assert result["counts"] == {"error": sum(i.severity == "error" for i in issues),
                                "warning": sum(i.severity == "warning" for i in issues),
                                "info": sum(i.severity == "info" for i in issues)}
    assert "REF_UNKNOWN_LOCATION" in text
    for issue in issues:
        assert issue.rule in text
    marked = [c for c in root.iter(f"{SVG}circle") if c.get("class") == "finding error"]
    assert len(marked) == result["counts"]["error"] >= 1


def test_track_is_coloured_by_category(hillside, tmp_path):
    write_conventions_map(str(hillside), str(tmp_path / "map.svg"))
    root = ET.parse(tmp_path / "map.svg").getroot()
    strokes = {el.get("stroke") for el in root.iter() if el.get("class") == "track"}
    assert CATEGORY_COLORS["mainline"] in strokes
    assert CATEGORY_COLORS["storage"] in strokes


def test_scoped_to_a_group(hillside, tmp_path):
    """groups= draws only those layers, and only their notes; the check
    still runs on the whole layout."""
    result = write_conventions_map(str(hillside), str(tmp_path / "main.svg"),
                                   groups=["Mainline"])
    root = ET.parse(tmp_path / "main.svg").getroot()
    strokes = {el.get("stroke") for el in root.iter() if el.get("class") == "track"}
    assert strokes == {CATEGORY_COLORS["mainline"]}
    texts = _texts(root)
    assert not any(t and "AL_FEED" in t.split() for t in texts)
    assert result["notes"] == 5        # MP_ZERO, AL, BI, CE and CE's terminus


def test_a_clean_layout_says_so(tmp_path):
    out = tmp_path / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    generate_track_plan(str(HILLSIDE), str(out))
    for chapter in sorted(PLAN["chapters"]):
        for item in PLAN["chapters"][chapter]["notes"]:
            _write(out, item["layer"], item["at"], item["note"])
    result = write_conventions_map(str(out))
    assert result["counts"] == {"error": 0, "warning": 0, "info": 0}
    texts = " ".join(t for t in _texts(ET.parse(result["output_path"]).getroot()) if t)
    assert "No findings" in texts
