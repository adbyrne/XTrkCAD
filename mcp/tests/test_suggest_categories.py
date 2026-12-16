"""suggest_categories: a category for every track, from the track alone.

Hillside (generate_layout + generate_track_plan) is the answer key: the
generator puts every track on its category layer. Moved all onto one layer,
the tool has to put them back, apart from its service track, which has no
turntable and so nothing to tell it from a spur.
"""

from pathlib import Path

import pytest

from xtrkcad_mcp.categories import move_tracks, propose, turnout_routes
from xtrkcad_mcp.parser import parse_file
from xtrkcad_mcp.server import (
    generate_layout,
    generate_track_plan,
    suggest_categories,
    write_json_note,
)

FIXTURES = Path(__file__).parent / "fixtures"
HILLSIDE = FIXTURES / "hillside_division.yaml"
DVRR = Path(__file__).parents[2] / "app" / "lib" / "examples" / "Showcase layouts" / \
    "DVRR v3.0 E Stroudsburg - Pt Jervis.xtc"
SERVICE = {56, 57, 58}          # Hillside's engine track: no turntable
HY_YARD = [13, 14, 15, 16, 17, 18, 19, 20, 21]


@pytest.fixture(scope="module")
def hillside(tmp_path_factory):
    out = tmp_path_factory.mktemp("categories") / "hillside.xtc"
    generate_layout(str(HILLSIDE), str(out))
    assert generate_track_plan(str(HILLSIDE), str(out))["written"] is True
    return out


def _layer_names(path):
    layout = parse_file(path)
    return {t.id: layout.layers[t.layer].name for t in layout.tracks}


def _flattened(source, tmp_path, notes=()):
    """A copy of the layout with every track, and the given notes, on layer 0."""
    path = tmp_path / "flat.xtc"
    path.write_bytes(source.read_bytes())
    for note in notes:
        assert "error" not in write_json_note(str(path), **note)
    layout = parse_file(path)
    lines, moved = move_tracks(path.read_text(encoding="utf-8").splitlines(),
                               {t.id: 0 for t in layout.tracks})
    text = "\n".join(lines) + "\n"
    for note in layout.notes:
        old = f"NOTE {note.id} {note.layer} "
        assert text.count(old) == 1
        text = text.replace(old, f"NOTE {note.id} 0 ")
    path.write_text(text, encoding="utf-8")
    assert moved == len(layout.tracks)
    return path


def test_turnout_routes_come_from_its_p_lines(hillside):
    turnout = next(t for t in parse_file(hillside).tracks if t.id == 13)
    assert turnout_routes(turnout) == [("Normal", [(0, 1)]), ("Reverse", [(0, 2)])]


def test_hillside_categories_match_its_layers(hillside):
    layout = parse_file(hillside)
    proposal = propose(layout)
    wrong = {t.id for t in layout.tracks
             if proposal.category.get(t.id) != layout.layers[t.layer].name[3:].lower()}
    assert wrong == SERVICE
    assert {proposal.category[t] for t in SERVICE} == {"storage"}
    assert proposal.by_hand == []


def test_a_yard_at_the_end_of_the_main_is_a_question(hillside):
    """HY, the yard the main ends in: staging, or a yard? The track can't say."""
    proposal = propose(parse_file(hillside))
    assert [q["track_ids"] for q in proposal.questions] == [HY_YARD]
    assert {proposal.category[t] for t in HY_YARD} == {"main", "storage"}


def test_dry_run_changes_nothing(hillside, tmp_path):
    flat = _flattened(hillside, tmp_path)
    before = flat.read_bytes()
    result = suggest_categories(str(flat))
    assert flat.read_bytes() == before and "moved" not in result
    cats = result["categories"]
    assert set(cats) == {"main", "passing", "storage"}
    assert sum(c["count"] for c in cats.values()) == len(parse_file(flat).tracks)
    assert cats["main"]["why"] and cats["storage"]["length_ft"] > 0
    # No layer says staging, so nothing is: HY, at the main's end, is a question.
    assert "staging" not in cats and result["questions"]
    assert "rest of the world" in result["questions"][0]["why"]


def test_track_ids_only_with_detail(hillside, tmp_path):
    """A big layout has hundreds of tracks per category: the ids are left
    out unless asked for. Counts, lengths and reasons always come; the
    questions and by_hand keep their ids, as the user acts on them."""
    flat = _flattened(hillside, tmp_path)
    short = suggest_categories(str(flat))
    full = suggest_categories(str(flat), detail=True)
    assert all("track_ids" not in c for c in short["categories"].values())
    assert all(c["track_ids"] for c in full["categories"].values())
    assert 56 in full["categories"]["storage"]["track_ids"]
    for cat, info in full["categories"].items():
        assert len(info["track_ids"]) == info["count"]
        info = dict(info)
        del info["track_ids"]
        assert short["categories"][cat] == info
    assert short["questions"] == full["questions"] and short["questions"][0]["track_ids"]
    assert short["by_hand"] == full["by_hand"]
    written = suggest_categories(str(flat), write=True)
    assert written["moved"] == len(parse_file(flat).tracks)
    assert all("track_ids" not in c for c in written["categories"].values())


def test_write_puts_every_track_back_on_its_layer(hillside, tmp_path):
    flat = _flattened(hillside, tmp_path)
    result = suggest_categories(str(flat), write=True,
                                overrides={str(t): "service" for t in SERVICE})
    assert result["moved"] == len(parse_file(flat).tracks)
    assert result["layers_added"] == [] and Path(result["backup_path"]).exists()
    assert _layer_names(flat) == _layer_names(hillside)


def test_notes_move_with_their_tracks(hillside, tmp_path):
    """A note on layer 0 beside a track that moves goes with it."""
    main_track, passing_track = 60, 26
    names = _layer_names(hillside)
    assert (names[main_track], names[passing_track]) == ("L1-Main", "L1-Passing")
    flat = _flattened(hillside, tmp_path, notes=[
        {"note": {"kind": "station", "id": "AL", "name": "Alder"}, "track_id": main_track},
        {"note": {"kind": "house_track", "id": "AL"}, "track_id": passing_track},
    ])
    result = suggest_categories(str(flat), write=True)
    assert result["notes_moved"] == 2
    layout = parse_file(flat)
    assert sorted(layout.layers[n.layer].name for n in layout.notes) == ["L1-Main", "L1-Passing"]


def test_write_adds_missing_layers(hillside, tmp_path):
    """A layout without the category layers gets them (add_track_layers),
    with one backup of the original."""
    flat = _flattened(hillside, tmp_path)
    text = flat.read_text(encoding="utf-8")
    renamed = text.replace('"L1-Passing"', '"Sidings"')
    assert renamed != text
    flat.write_text(renamed, encoding="utf-8")
    result = suggest_categories(str(flat), write=True)
    assert "L1-Passing" in result["layers_added"]
    assert Path(result["backup_path"]).read_text(encoding="utf-8") == renamed
    assert not list(tmp_path.glob("flat_v2.xtc"))
    layout = parse_file(flat)
    passing = {t for t, name in _layer_names(flat).items() if name == "L1-Passing"}
    assert passing == {t.id for t in layout.tracks
                       if _layer_names(hillside)[t.id] == "L1-Passing"}


def test_overrides_keep_and_errors(hillside, tmp_path):
    flat = _flattened(hillside, tmp_path)
    result = suggest_categories(str(flat), write=True, overrides={"56": "keep"}, detail=True)
    assert _layer_names(flat)[56] == "Floor"
    assert 56 not in result["categories"]["storage"]["track_ids"]
    assert "error" in suggest_categories(str(flat), overrides={"56": "yard"})
    assert "error" in suggest_categories(str(flat), overrides={"99999": "main"})
    assert "error" in suggest_categories(str(tmp_path / "x.xtce"))


@pytest.mark.skipif(not DVRR.parents[1].is_dir(), reason="XTrkCAD's example layouts aren't here")
def test_dvrr():
    """The tutorial appendix's example: point to point, staging at both ends,
    a sectional turntable, and turnouts whose diverging route is the main."""
    layout = parse_file(DVRR)
    proposal = propose(layout)
    by_id = {t.id: t for t in layout.tracks}
    staging = [layout.layers[by_id[t].layer].name.split()[0] for t in proposal.main
               if "Staging" in layout.layers[by_id[t].layer].name]
    assert {staging[0], staging[-1]} == {"North", "South"}
    assert len(proposal.main) > 150
    counts = {c: sum(1 for v in proposal.category.values() if v == c)
              for c in set(proposal.category.values())}
    assert counts["staging"] > 150 and counts["service"] > 20 and counts["passing"] > 30
    # Staging only where the user named it: DVRR's two staging layers.
    assert proposal.staging_layers == {
        layout.layers[i].name for i in layout.layers if "Staging" in layout.layers[i].name}
    turntable = next(t for t in layout.tracks if len(t.endpoints) > 4)
    assert proposal.category[turntable.id] == "service"
