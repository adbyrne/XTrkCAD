"""car_length (spec 4.1): a railroad's car length, in scale feet over the
couplers, overridden by a subdivision's; every capacity counts in it.

conventions_clean.xtc: railroad NYE (group NYE) with subdivision NLS, HO.
Its industry QM1's spur is 240 in: 40 HO default cars (43.55 ft), 34 cars
of 50 ft (87.1 / 50 per model foot), 29 of 60 ft.
"""

from pathlib import Path

import pytest

from xtrkcad_mcp.conventions import car_basis, check_conventions
from xtrkcad_mcp.export_v2 import build_export_v2
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import get_operation_density

FIXTURES_DIR = Path(__file__).parent / "fixtures"
CLEAN = FIXTURES_DIR / "conventions_clean.xtc"
RAILROAD_END = '""reporting_marks"": ""NYE"", ""group"": ""NYE""}"'
SUBDIVISION_END = '""railroad"": ""NYE""}"'


def _layout(tmp_path, railroad=None, subdivision=None):
    text = CLEAN.read_text(encoding="utf-8")
    if railroad is not None:
        text = text.replace(RAILROAD_END, RAILROAD_END[:-2] + f', ""car_length"": {railroad}}}"')
    if subdivision is not None:
        text = text.replace(SUBDIVISION_END,
                            SUBDIVISION_END[:-2] + f', ""car_length"": {subdivision}}}"')
    path = tmp_path / "layout.xtc"
    path.write_text(text, encoding="utf-8")
    return path


def _qm1(export):
    return next(i for i in export["industries"] if i["id"] == "QM1")


def test_without_car_length_nothing_changes(tmp_path):
    layout = parse_file(_layout(tmp_path))
    basis = car_basis(layout)
    assert basis.by_owner == {} and basis.layout_ft is None
    assert basis.default_ft() == pytest.approx(43.55)
    export = build_export_v2(layout)
    assert (_qm1(export)["spur_capacity_cars"], _qm1(export)["car_length_ft"]) == (40, 43.55)


def test_railroad_car_length(tmp_path):
    export = build_export_v2(parse_file(_layout(tmp_path, railroad=50)))
    rr = export["railroads"][0]
    assert rr["car_length_ft"] == 50 and rr["subdivisions"][0]["car_length_ft"] == 50
    assert (_qm1(export)["spur_capacity_cars"], _qm1(export)["car_length_ft"]) == (34, 50)
    for yard in export["yards"]:
        for track in yard["tracks"]:
            assert track["car_length_ft"] == 50


def test_subdivision_overrides_railroad(tmp_path):
    export = build_export_v2(parse_file(_layout(tmp_path, railroad=50, subdivision=60)))
    rr = export["railroads"][0]
    assert rr["car_length_ft"] == 50 and rr["subdivisions"][0]["car_length_ft"] == 60
    assert (_qm1(export)["spur_capacity_cars"], _qm1(export)["car_length_ft"]) == (29, 60)


def test_every_track_layer_gets_the_railroads_length(tmp_path):
    layout = parse_file(_layout(tmp_path, railroad=50))
    basis = car_basis(layout)
    assert basis.layout_ft == 50 and not basis.mixed
    assert {basis.for_layer(t.layer) for t in layout.tracks} == {50}


def test_long_cars_overfill_the_car_spots(tmp_path):
    """The check counts car spots against the track in the railroad's cars."""
    rules = [i.rule for i in check_conventions(parse_file(_layout(tmp_path, railroad=500)))]
    assert "CAR_SPOTS_EXCEED_TRACK" in rules
    rules = [i.rule for i in check_conventions(parse_file(_layout(tmp_path)))]
    assert "CAR_SPOTS_EXCEED_TRACK" not in rules


@pytest.mark.parametrize("value", ['""50""', "0", "-3", "true"])
def test_car_length_must_be_a_positive_number(tmp_path, value):
    issues = check_conventions(parse_file(_layout(tmp_path, railroad=value)))
    assert any(i.rule == "NOTE_FIELD_TYPE" and "car_length" in i.message for i in issues)


def test_op_density_counts_in_the_railroads_cars(tmp_path):
    path = _layout(tmp_path, railroad=50)
    data = get_operation_density(str(path))
    assert data["car_length_model_in"] == pytest.approx(50 * 12 / 87.1, abs=0.01)
    # An explicit argument still wins.
    assert get_operation_density(str(path), car_length_model_in=6.0)["car_length_model_in"] == 6.0
