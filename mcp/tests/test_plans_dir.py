"""Every file a tool takes or writes is relative to XTRKCAD_PLANS_DIR.

The tutorial calls tools with bare file names ("hillside_division.yaml",
"hillside_division.xtc", "hillside_operations.yaml"). With the plans folder
set, those are that folder's files, inputs and outputs alike, whatever the
server's own working directory is (a desktop app's isn't obvious).
"""

import os
import shutil
from pathlib import Path

import pytest

from xtrkcad_mcp import server

FIXTURES = Path(__file__).parent / "fixtures"
HILLSIDE_FILES = ["hillside_division.yaml", "hillside_floor_plan.yaml",
                  "hillside_benchwork.yaml", "hillside_track_plan.yaml"]


@pytest.fixture
def plans(tmp_path, monkeypatch):
    folder = tmp_path / "Layouts"
    folder.mkdir()
    for f in HILLSIDE_FILES:
        shutil.copy(FIXTURES / f, folder / f)
    shutil.copy(FIXTURES / "tutorial" / "hillside_operations.yaml", folder)
    elsewhere = tmp_path / "elsewhere"
    elsewhere.mkdir()
    monkeypatch.chdir(elsewhere)                 # the server's working directory
    monkeypatch.setattr(server, "_PLANS_DIR", folder)
    return folder


def test_config_files_are_found_in_the_plans_folder(plans):
    assert server.load_layout_config("hillside_division.yaml")["ready"] is True
    result = server.generate_layout("hillside_division.yaml", "hillside_division.xtc")
    assert Path(result["output_path"]) == plans / "hillside_division.xtc"
    assert server.generate_track_plan("hillside_division.yaml",
                                      "hillside_division.xtc")["written"] is True


def test_outputs_land_in_the_plans_folder(plans):
    server.generate_layout("hillside_division.yaml", "hillside_division.xtc")
    server.write_plan_view("hillside_division.yaml", "plan.svg", level=1)
    server.write_gaps_report("hillside_division.xtc", "gaps.txt")
    server.write_benchwork_report("hillside_division.yaml", "bench.txt")
    for name in ("plan.svg", "gaps.txt", "bench.txt"):
        assert (plans / name).exists(), name
    assert os.listdir(".") == []                 # nothing in the working directory


def test_operations_file_in_the_plans_folder(plans):
    server.generate_layout("hillside_division.yaml", "hillside_division.xtc")
    server.generate_track_plan("hillside_division.yaml", "hillside_division.xtc")
    result = server.make_timetable("hillside_division.xtc", "hillside_operations.yaml",
                                   "timetable.md")
    # No notes yet: the check's error stops it, but the file was found and read.
    assert result["made"] is False and result["errors"]
    assert not (plans / "timetable.md").exists()


# -- the settings, as typed into a desktop app's config (dev ML #4824) ----------

@pytest.mark.parametrize("typed", ["  {}", "{} ", '"{}"', " '{}' "])
def test_stray_spaces_and_quotes_are_dropped(tmp_path, monkeypatch, typed):
    """Ken's config had " C:\\\\msys64\\\\home\\\\...\\\\Layouts": the leading space
    made a folder that never exists, and list_track_plans said nothing."""
    from xtrkcad_mcp.envpaths import env_path
    monkeypatch.setenv("XTRKCAD_PLANS_DIR", typed.format(tmp_path))
    assert env_path("XTRKCAD_PLANS_DIR") == tmp_path


def test_blank_variable_is_unset(monkeypatch):
    from xtrkcad_mcp.envpaths import env_path
    monkeypatch.setenv("XTRKCAD_PLANS_DIR", "  ")
    assert env_path("XTRKCAD_PLANS_DIR") is None


def test_missing_folder_is_an_error_naming_it(tmp_path, monkeypatch):
    """Not an empty list, which looks like an empty folder."""
    missing = tmp_path / "no such folder"
    monkeypatch.setattr(server, "_PLANS_DIR", missing)
    with pytest.raises(ValueError, match="XTRKCAD_PLANS_DIR.*not a folder"):
        server.list_track_plans()
    assert "not a folder" in server.list_plans_resource()
    with pytest.raises(ValueError, match="no such folder"):
        server.list_track_plans(str(missing))


def test_empty_folder_is_an_empty_list(tmp_path, monkeypatch):
    monkeypatch.setattr(server, "_PLANS_DIR", tmp_path)
    assert server.list_track_plans() == []


def test_check_setup_all_well(plans, monkeypatch):
    monkeypatch.setenv("XTRKCAD_PLANS_DIR", str(plans))
    server.generate_layout("hillside_division.yaml", "hillside_division.xtc")
    result = server.check_setup()
    assert result["problems"] == []
    assert result["layouts_folder"] == {"path": str(plans.resolve()),
                                        "set_by_XTRKCAD_PLANS_DIR": True,
                                        "exists": True, "layouts": 1}
    assert result["params_folders"]          # the source tree's app/lib/params


def test_check_setup_names_a_wrong_folder(tmp_path, monkeypatch):
    missing = tmp_path / "Layouts"
    monkeypatch.setenv("XTRKCAD_PLANS_DIR", f" {missing}")
    monkeypatch.setattr(server, "_PLANS_DIR", missing)
    problems = server.check_setup()["problems"]
    assert len(problems) == 1 and "not a folder" in problems[0] and str(missing) in problems[0]


def test_check_setup_without_the_variable(tmp_path, monkeypatch):
    monkeypatch.delenv("XTRKCAD_PLANS_DIR", raising=False)
    monkeypatch.chdir(tmp_path)
    monkeypatch.setattr(server, "_PLANS_DIR", Path("."))
    problems = server.check_setup()["problems"]
    assert len(problems) == 1 and "not set" in problems[0]


def test_check_setup_without_params(plans, monkeypatch):
    from xtrkcad_mcp import trackgeom
    monkeypatch.setenv("XTRKCAD_PLANS_DIR", str(plans))
    monkeypatch.setattr(trackgeom, "params_dirs", lambda: [])
    problems = server.check_setup()["problems"]
    assert len(problems) == 1 and "XTRKCAD_PARAMS_DIR" in problems[0]
