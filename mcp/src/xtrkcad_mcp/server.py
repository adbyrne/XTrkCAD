"""XTrkCAD MCP server — layout read and write tools."""

import datetime
import html
import logging
import math
import os
from pathlib import Path

from mcp.server.fastmcp import FastMCP

from xtrkcad_mcp.config import load_config
from xtrkcad_mcp.envpaths import env_path
from xtrkcad_mcp.conventions import CONVENTIONS_VERSION, check_conventions as _check_conventions
from xtrkcad_mcp.export_v2 import build_export_v2
from xtrkcad_mcp.od_views import note_views, txt_table, view_sections
from xtrkcad_mcp import station_distances as _sd
from xtrkcad_mcp.models import (
    SCALE_RATIOS,
    Layout,
    arc_polyline,
    category_from_layer_name,
    level_from_layer_name,
    max_to_main_label,
    turntable_like_ids,
)
from xtrkcad_mcp.svg_views import generate_elevation_view, generate_plan_view
from xtrkcad_mcp.parser import TRACK_KINDS, parse_file
from xtrkcad_mcp.stations import (
    build_layout_export,
    compute_capacities,
    compute_distances,
    extract_stations,
    list_annotated_segments,
    load_stations_config,
    model_in_to_proto_ft,
    validate_layout_annotations,
)

logging.basicConfig(level=os.environ.get("XTRKCAD_LOG_LEVEL", "INFO"))
logger = logging.getLogger(__name__)

mcp = FastMCP("xtrkcad")

_PLANS_DIR = env_path("XTRKCAD_PLANS_DIR") or Path(".")


# Every tool that rewrites a layout says this (MCP review 2026-11-20, finding 2).
CLOSE_IN_XTRKCAD = ("Save and close the layout in XTrkCAD before a tool edits it, and open it "
                    "again after (File > Open): XTrkCAD doesn't lock files, so whichever "
                    "saves last wins.")


def _resolve_plans_dir(directory: str | None) -> Path:
    if directory:
        return Path(directory).expanduser()
    return _PLANS_DIR


def _resolve_plan(path: str) -> Path:
    p = Path(path).expanduser()
    if p.is_absolute():
        return p
    return _PLANS_DIR / p


def _scope_layer_set(
    layout: Layout, layers: list[str] | None, groups: list[str] | None,
) -> set[int] | None:
    """The layer indexes selected by layers and groups, or None for all.

    layers takes layer names or index numbers; groups takes Layer Group
    names. Both match names case-insensitively, and the result is their
    union. Unknown names raise ValueError listing the available ones.
    """
    if not layers and not groups:
        return None
    selected: set[int] = set()
    by_name = {info.name.lower(): idx for idx, info in layout.layers.items()}
    for item in layers or []:
        key = str(item).strip()
        if key.isdigit() and int(key) in layout.layers:
            selected.add(int(key))
        elif key.lower() in by_name:
            selected.add(by_name[key.lower()])
        else:
            available = ", ".join(info.name for info in layout.layers.values())
            raise ValueError(f"No layer {key!r} in this layout. Layers: {available}")
    group_by_name = {g.name.lower(): g for g in layout.layer_groups}
    for item in groups or []:
        group = group_by_name.get(str(item).strip().lower())
        if group is None:
            available = ", ".join(g.name for g in layout.layer_groups) or "none"
            raise ValueError(f"No Layer Group {item!r} in this layout. Groups: {available}")
        selected.update(group.layers)
    return selected


def _car_basis(path: str | Path):
    """The car lengths (railroad/subdivision ``car_length``) of the whole
    layout file: a layers/groups filter may leave the railroad note out."""
    from xtrkcad_mcp.conventions import car_basis
    return car_basis(parse_file(_resolve_plan(str(path))))


def _load_layout(
    path: str | Path,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> Layout:
    """Parse a layout, keeping only the tracks and notes on the selected
    layers and Layer Groups (see _scope_layer_set). With neither given, the
    whole layout is returned."""
    layout = parse_file(_resolve_plan(str(path)))
    scope = _scope_layer_set(layout, layers, groups)
    return layout if scope is None else layout.scoped_to_layers(scope)




# ---------------------------------------------------------------------------
# Tools — file discovery
# ---------------------------------------------------------------------------


@mcp.tool()
def check_setup() -> dict:
    """Show how the server is set up, and what is wrong with it: the first
    thing to run when it doesn't find layouts or turnouts.

    Returns:
        version: the server's version.
        layouts_folder: the folder file names are relative to
            (XTRKCAD_PLANS_DIR), whether it exists and how many layouts
            (.xtc, .xtce) it holds.
        params_folders: the XTrkCAD parameter folders the server found
            (turnouts for generate_track_plan), XTRKCAD_PARAMS_DIR first.
        problems: what to fix, in words to pass on to the user; empty when
            all is well.
    """
    from importlib.metadata import PackageNotFoundError, version
    from xtrkcad_mcp.trackgeom import params_dirs, params_hint

    try:
        server_version = version("xtrkcad-mcp")
    except PackageNotFoundError:
        server_version = "unknown (run from a source tree)"
    problems: list[str] = []
    plans_set = env_path("XTRKCAD_PLANS_DIR") is not None
    folder = _PLANS_DIR.resolve()
    layouts = (sum(1 for p in folder.rglob("*") if p.suffix.lower() in {".xtc", ".xtce"})
               if folder.is_dir() else 0)
    if not plans_set:
        problems.append("XTRKCAD_PLANS_DIR is not set: file names are relative to the "
                        f"server's working folder, {str(folder)!r}. Set it to your layouts "
                        "folder in the server's settings and restart the assistant.")
    elif not folder.is_dir():
        problems.append(f"XTRKCAD_PLANS_DIR is {str(_PLANS_DIR)!r}, which is not a folder "
                        "on this computer. Check the path (a stray space or quote counts) "
                        "and restart the assistant.")
    params = params_dirs()
    if not params:
        problems.append("No XTrkCAD parameter files found, so generate_track_plan can't "
                        "place turnouts. " + params_hint())
    return {
        "version": server_version,
        "layouts_folder": {"path": str(folder), "set_by_XTRKCAD_PLANS_DIR": plans_set,
                           "exists": folder.is_dir(), "layouts": layouts},
        "params_folders": [str(d) for d in params],
        "XTRKCAD_PARAMS_DIR": str(env_path("XTRKCAD_PARAMS_DIR") or ""),
        "problems": problems,
    }


@mcp.tool()
def list_track_plans(directory: str = "") -> list[str]:
    """List all XTrkCAD layout files (.xtc and .xtce) in a directory.

    Args:
        directory: Path to search. Uses XTRKCAD_PLANS_DIR if empty.

    Returns:
        Sorted list of absolute file paths; empty when the folder has none.
        A folder that doesn't exist is an error that names it: a wrong
        XTRKCAD_PLANS_DIR, not an empty folder (check_setup shows the
        server's settings).
    """
    base = _resolve_plans_dir(directory)
    if not base.is_dir():
        where = ("XTRKCAD_PLANS_DIR, the layouts folder in the server's settings,"
                 if not directory else "The folder")
        raise ValueError(f"{where} is {str(base)!r}, which is not a folder on this "
                         "computer. Check the path (a stray space or quote counts), "
                         "or give the folder's full path.")
    return sorted(
        str(p) for p in base.rglob("*") if p.suffix.lower() in {".xtc", ".xtce"}
    )


# ---------------------------------------------------------------------------
# Tools — layout generation (config + questionnaire)
# ---------------------------------------------------------------------------


@mcp.tool()
def load_layout_config(config_path: str) -> dict:
    """Parse and validate a layout YAML config file.

    Returns a summary of the layout to be generated, or a list of missing
    required fields with the questions to ask the user. Use this as the first
    step before generating a layout.

    Args:
        config_path: Path to the YAML config file.

    Returns:
        Dict with:
          ready    — True if all required fields are present
          summary  — human-readable plan (populated when ready=True)
          missing  — list of {field, question} for fields still needed
          warnings — list of validation warnings
          config   — parsed config values (name, scale, room, benchwork, ...)
    """
    result = load_config(_resolve_plan(config_path))
    cfg = result.config
    fp = cfg.floor_plan
    return {
        "ready": result.ready,
        "summary": result.summary,
        "missing": [{"field": f, "question": q} for f, q in result.missing],
        "warnings": result.warnings,
        "config": {
            "name": cfg.name,
            "scale": cfg.scale,
            "room_width_ft": cfg.room_width_ft,
            "room_depth_ft": cfg.room_depth_ft,
            "mainline": cfg.mainline,
            "curve_radius_in": cfg.curve_radius_in,
            "switch_size": cfg.switch_size,
            "levels": cfg.levels,
            "level_separation_in": cfg.level_separation_in,
            "benchwork_file": cfg.benchwork_file,
            "benchwork_sections": [
                {
                    "label": bw.label,
                    "level": bw.level,
                    "vertex_count": len(bw.vertices),
                }
                for bw in cfg.benchwork_sections
            ],
            "floor_plan_file": cfg.floor_plan_file,
            "floor_plan": {
                "width_in": fp.total_width_in,
                "depth_in": fp.total_depth_in,
                "rooms": len(fp.rooms),
                "doors": len(fp.doors),
                "partitions": len(fp.partitions),
                "restricted": len(fp.restricted),
            } if fp else None,
            "track_plan_file": cfg.track_plan_file,
        },
    }


@mcp.tool()
def generate_layout(config_path: str, output_path: str = "") -> dict:
    """Generate an initial .xtc layout file from a YAML config: the room,
    floor plan, benchwork, and the standard layers and Layer Groups. It lays
    no track; generate_track_plan does that next.

    If the config is missing required fields (name, scale, room) the tool
    returns a questionnaire — a list of fields to prompt the user for —
    instead of generating. Fix the config and call again.

    Any existing .xtc at output_path is versioned (copied to _v1.xtc, _v2.xtc,
    etc.) before overwriting.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        config_path: Path to the YAML layout config file.
        output_path: Path for the .xtc output. Defaults to the config
                     directory, named after the layout (e.g. my_layout.xtc).

    Returns:
        Dict with output_path, backup_path, warnings, and config summary — or
        missing/warnings if config incomplete.
    """
    from xtrkcad_mcp.config import load_config
    from xtrkcad_mcp.generator import default_output_path, generate
    from pathlib import Path

    cfg_result = load_config(_resolve_plan(config_path))

    if not cfg_result.ready:
        return {
            "ready": False,
            "missing": [{"field": f, "question": q} for f, q in cfg_result.missing],
            "warnings": cfg_result.warnings,
            "summary": "Config incomplete — answer the missing fields and try again.",
        }

    config = cfg_result.config
    cfg_path = _resolve_plan(config_path)
    out = _resolve_plan(output_path) if output_path else default_output_path(config, cfg_path)

    result = generate(config, out)

    return {
        "ready": True,
        "output_path": str(result.output_path),
        "backup_path": str(result.backup_path) if result.backup_path else None,
        "warnings": result.warnings,
        "summary": cfg_result.summary,
    }


_OBJECT_KEYWORDS = ("STRAIGHT", "CURVE", "TURNOUT", "TURNTABLE", "JOINT", "BEZIER",
                    "CORNU", "DRAW", "NOTE", "TEXT", "BLOCK", "SWITCHMOTOR", "SIGNAL",
                    "CONTROL", "SENSOR", "STRUCTURE", "CAR")


def _max_object_id(text: str) -> int:
    best = 0
    for line in text.splitlines():
        parts = line.split(None, 2)
        if len(parts) >= 2 and parts[0] in _OBJECT_KEYWORDS and parts[1].isdigit():
            best = max(best, int(parts[1]))
    return best


def _round_point(p) -> list[float]:
    return [round(p[0], 2), round(p[1], 2)]


@mcp.tool()
def generate_track_plan(config_path: str, layout_path: str, output_path: str = "") -> dict:
    """Lay a track plan along the benchwork shelves of a generated layout.

    The track plan is the config's track_plan_file (or inline track_plan):
    the shelves the main runs along, in order, a stub yard at the start and
    stations along the way (passing siding or terminus runaround, and
    spurs). Run generate_layout first: its .xtc has the benchwork and the
    L<n>-Main/Passing/Storage/Service layers the track goes on. Turnouts
    come from XTrkCAD's parameter files (e.g. "PECO Code 83 #6").

    Nothing is written while anything doesn't fit; the errors say what and
    by how much. A layout that already has track on the plan's level is
    refused: generate the layout again to start over.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        config_path: The layout config YAML (with track_plan_file).
        layout_path: The .xtc from generate_layout.
        output_path: Where to write; defaults to layout_path, which is first
            backed up as <name>_vN.xtc.

    Returns:
        {written, output_path, backup_path, pieces, open_ends, features,
        errors}. features: the yard (each track's capacity_in and
        capacity_cars), stations and spurs (capacity_in, capacity_cars:
        what the track holds between its clearance points; clear_in: its
        straight part; clearance_in: from the points to the clearance
        point), a terminus's tail, a spur's layer and end point.

    Lengths in the plan are what a track holds, between clearance points:
    where it is ``clearance`` (default 13 ft scaled) from the track it
    leaves, so a car there doesn't foul it.
    """
    from xtrkcad_mcp.generator import _version_backup
    from xtrkcad_mcp.track_plan import PlanError, build_track_plan, parse_track_plan

    def refused(*errors: str) -> dict:
        return {"written": False, "errors": list(errors)}

    cfg_result = load_config(_resolve_plan(config_path))
    config = cfg_result.config
    if config.track_plan is None:
        return refused("the config has no track_plan_file or track_plan"
                       + (f" ({'; '.join(cfg_result.warnings)})" if cfg_result.warnings
                          else ""))
    try:
        spec = parse_track_plan(config.track_plan, config)
    except PlanError as e:
        return refused(str(e))
    src = _resolve_plan(layout_path)
    if not src.exists():
        return refused(f"layout not found: {src}; run generate_layout first")
    layout = parse_file(src)
    layers = {info.name: idx for idx, info in layout.layers.items()}
    level_layers = {idx for name, idx in layers.items()
                    if name.startswith(f"L{spec.level}-")}
    existing = [t for t in layout.tracks if t.layer in level_layers and t.kind != "DRAW"]
    if existing:
        return refused(f"{src.name} already has {len(existing)} track pieces on level "
                       f"{spec.level}; generate the layout again to start over")
    try:
        result = build_track_plan(spec, config, layers)
    except (PlanError, LookupError) as e:
        return refused(str(e))
    if result.errors:
        return refused(*result.errors)

    text = src.read_text(encoding="utf-8")
    records = result.model.xtc_records(first_id=_max_object_id(text) + 1)
    lines = text.rstrip("\n").split("\n")
    tail = []
    if lines and lines[-1].strip() == "END$TRACKS":
        tail = [lines.pop()]
    out = _resolve_plan(output_path) if output_path else src
    backup = _version_backup(out)
    out.write_text("\n".join(lines + records + tail) + "\n", encoding="utf-8")

    def clean(feature: dict) -> dict:
        return {k: (_round_point(v) if k in ("throat", "end") else
                    [_round_point(p) for p in v] if k == "switches" else v)
                for k, v in feature.items()}

    return {
        "written": True,
        "output_path": str(out),
        "backup_path": str(backup) if backup else None,
        "pieces": len(result.model.pieces),
        "open_ends": len(result.model.open_ends()),
        "features": [clean(f) for f in result.features],
        "errors": [],
    }


@mcp.tool()
def merge_benchwork(
    layout_path: str,
    config_path: str,
    output_path: str = "",
) -> dict:
    """Replace floor/benchwork layers in an existing layout with fresh content
    from a YAML config, preserving all track objects and NOTE annotations.

    Use this to fix incorrectly-drawn benchwork in a hand-drawn layout without
    losing any track work. The existing file must already have Floor and
    L{n}-Benchwork layers matching the generator's naming scheme — the tool
    raises an error if those layers are missing.

    Any existing file at output_path is versioned (copied to _v1.xtc, etc.)
    before overwriting. If output_path is omitted the existing file is
    replaced in-place (also versioned).

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        layout_path: Path to the existing .xtc file with track objects.
        config_path: Path to the YAML layout config file.
        output_path: Destination path. Defaults to layout_path (in-place).

    Returns:
        Dict with output_path, backup_path, kept_tracks, kept_notes,
        kept_walls, replaced_draws, new_draw_count, and warnings.
    """
    from xtrkcad_mcp.generator import MergeResult, merge_benchwork_into

    cfg_result = load_config(_resolve_plan(config_path))
    if not cfg_result.ready:
        return {
            "ready": False,
            "missing": [{"field": f, "question": q} for f, q in cfg_result.missing],
            "warnings": cfg_result.warnings,
            "summary": "Config incomplete — answer the missing fields and try again.",
        }

    p = _resolve_plan(layout_path)
    out = _resolve_plan(output_path) if output_path else p
    try:
        result = merge_benchwork_into(p, cfg_result.config, out)
    except ValueError as e:
        return {"error": str(e)}

    return {
        "output_path": str(result.output_path),
        "backup_path": str(result.backup_path) if result.backup_path else None,
        "kept_tracks": result.kept_tracks,
        "kept_notes": result.kept_notes,
        "kept_walls": result.kept_walls,
        "replaced_draws": result.replaced_draws,
        "new_draw_count": result.new_draw_count,
        "warnings": result.warnings,
    }


# ---------------------------------------------------------------------------
# Tools — benchwork plan
# ---------------------------------------------------------------------------


def _poly_bbox(vertices: list) -> tuple[float, float, float, float]:
    """Return (min_x, min_y, max_x, max_y) of a vertex list."""
    xs = [v[0] for v in vertices]
    ys = [v[1] for v in vertices]
    return min(xs), min(ys), max(xs), max(ys)


def _poly_area(vertices: list) -> float:
    """Shoelace formula — signed area magnitude of a closed polygon."""
    n = len(vertices)
    if n < 3:
        return 0.0
    area = sum(
        vertices[i][0] * vertices[(i + 1) % n][1]
        - vertices[(i + 1) % n][0] * vertices[i][1]
        for i in range(n)
    )
    return abs(area) / 2.0


@mcp.tool()
def write_benchwork_report(
    config_path: str,
    output_path: str,
    format: str = "txt",
) -> str:
    """Write a benchwork plan report from a layout YAML config.

    Summarises every benchwork section by level: label, bounding box,
    approximate area, and vertex count.  Useful for reviewing the physical
    benchwork plan before generating a layout.

    Args:
        config_path: Path to the YAML layout config (or benchwork_file path).
        output_path: Destination path for the report.
        format: Output format — "txt" (default), "md", or "html".

    Returns:
        Confirmation message with the absolute path written.
    """
    cfg_result = load_config(_resolve_plan(config_path))
    cfg = cfg_result.config
    sections = cfg.benchwork_sections

    # Group by level
    by_level: dict[int, list] = {}
    for bw in sections:
        by_level.setdefault(bw.level, []).append(bw)

    title = f"Benchwork Plan Report: {cfg.name}" if cfg.name else "Benchwork Plan Report"

    # Build per-section rows: (label, level, bbox, area_sqin, area_sqft)
    def _section_row(bw):
        if bw.vertices:
            x0, y0, x1, y1 = _poly_bbox(bw.vertices)
            area_sqin = _poly_area(bw.vertices)
        else:
            x0 = y0 = x1 = y1 = 0.0
            area_sqin = 0.0
        area_sqft = area_sqin / 144.0
        return {
            "label": bw.label,
            "level": bw.level,
            "x0": x0, "y0": y0, "x1": x1, "y1": y1,
            "area_sqin": area_sqin,
            "area_sqft": area_sqft,
        }

    rows = [_section_row(bw) for bw in sections]

    out = _resolve_plan(output_path)
    fmt = _resolve_format(output_path, format)

    if fmt == "txt":
        lines = [
            title,
            f"  Config : {config_path}",
            f"  Scale  : {cfg.scale or '—'}",
            f"  Date   : {datetime.date.today()}",
            f"  Levels : {', '.join(str(lv) for lv in sorted(by_level)) or 'none'}",
            f"  Total sections: {len(sections)}",
        ]
        if cfg_result.warnings:
            for w in cfg_result.warnings:
                lines.append(f"  WARNING: {w}")
        if not sections:
            lines += ["", "  No benchwork sections defined."]
        else:
            for lv in sorted(by_level):
                lv_rows = [r for r in rows if r["level"] == lv]
                lv_area = sum(r["area_sqft"] for r in lv_rows)
                lines += [
                    "",
                    f"LEVEL {lv}  ({len(lv_rows)} section{'s' if len(lv_rows) != 1 else ''},"
                    f" ~{lv_area:.1f} sq ft total)",
                    f"  {'Section':<24s}  {'Bbox (x0–x1) × (y0–y1) in':32s}  {'Sqin':>8s}  {'Sqft':>6s}",
                    f"  {'-'*24}  {'-'*32}  {'-'*8}  {'-'*6}",
                ]
                for r in lv_rows:
                    bbox = f"({r['x0']:.0f}–{r['x1']:.0f}) × ({r['y0']:.0f}–{r['y1']:.0f})"
                    lines.append(
                        f"  {r['label']:<24s}  {bbox:<32s}  {r['area_sqin']:8.1f}  {r['area_sqft']:6.1f}"
                    )
            total_area = sum(r["area_sqft"] for r in rows)
            lines += [
                "",
                f"TOTAL BENCHWORK AREA: ~{total_area:.1f} sq ft",
                "",
                "Note: area is the polygon area of each section as defined; actual"
                " built area may vary.",
            ]
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")

    elif fmt == "md":
        md: list[str] = [
            f"# {title}", "",
            f"**Config:** {config_path}  |  **Scale:** {cfg.scale or '—'}"
            f"  |  **Date:** {datetime.date.today()}",
            f"**Levels:** {', '.join(str(lv) for lv in sorted(by_level)) or 'none'}"
            f"  |  **Total sections:** {len(sections)}",
        ]
        if cfg_result.warnings:
            md += ["", "> **Warnings:**"]
            for w in cfg_result.warnings:
                md.append(f"> - {w}")
        if not sections:
            md += ["", "_No benchwork sections defined._"]
        else:
            for lv in sorted(by_level):
                lv_rows = [r for r in rows if r["level"] == lv]
                lv_area = sum(r["area_sqft"] for r in lv_rows)
                md += [
                    "",
                    f"## Level {lv}  (~{lv_area:.1f} sq ft)", "",
                ]
                tbl_rows = [
                    [r["label"],
                     f"({r['x0']:.0f}–{r['x1']:.0f}) × ({r['y0']:.0f}–{r['y1']:.0f})",
                     f"{r['area_sqin']:.1f}",
                     f"{r['area_sqft']:.1f}"]
                    for r in lv_rows
                ]
                md += _md_table(["Section", "Bbox (in)", "Sq in", "Sq ft"], tbl_rows)
            total_area = sum(r["area_sqft"] for r in rows)
            md += [
                "",
                f"**Total benchwork area: ~{total_area:.1f} sq ft**",
                "",
                "_Area is the polygon area of each section as defined; actual built area may vary._",
            ]
        out.write_text("\n".join(md) + "\n", encoding="utf-8")

    else:  # html
        if not sections:
            body = f"<h1>{title}</h1><p>No benchwork sections defined.</p>"
        else:
            body = (
                f"<h1>{title}</h1>"
                f"<div class='summary'>"
                f"<p><strong>Config:</strong> {config_path} &nbsp;|&nbsp; "
                f"<strong>Scale:</strong> {cfg.scale or '—'} &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p>"
                f"<p><strong>Levels:</strong> {', '.join(str(lv) for lv in sorted(by_level))} "
                f"&nbsp;|&nbsp; <strong>Total sections:</strong> {len(sections)}</p>"
                f"</div>"
            )
            for lv in sorted(by_level):
                lv_rows = [r for r in rows if r["level"] == lv]
                lv_area = sum(r["area_sqft"] for r in lv_rows)
                tbl = _html_table(
                    ["Section", "Bbox (in)", "Sq in", "Sq ft"],
                    [[r["label"],
                      f"({r['x0']:.0f}–{r['x1']:.0f}) × ({r['y0']:.0f}–{r['y1']:.0f})",
                      f"{r['area_sqin']:.1f}",
                      f"{r['area_sqft']:.1f}"]
                     for r in lv_rows],
                )
                body += f"<h2>Level {lv} (~{lv_area:.1f} sq ft)</h2>{tbl}"
            total_area = sum(r["area_sqft"] for r in rows)
            body += (
                f"<p><strong>Total benchwork area: ~{total_area:.1f} sq ft</strong></p>"
                f"<p><em>Area is the polygon area of each section as defined; "
                f"actual built area may vary.</em></p>"
            )
        out.write_text(_html_page(title, body), encoding="utf-8")

    return f"Benchwork report written to {out}"


# ---------------------------------------------------------------------------
# Tools — layout summary
# ---------------------------------------------------------------------------


@mcp.tool()
def get_layout_summary(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> dict:
    """Return a summary of a layout: title, scale, room size, track counts.

    Args:
        path: Path to a .xtc or .xtce file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Dict with title1, title2, version, scale, room_width, room_height,
        track_counts (by type), total_tracks, layers, layer_group_count and
        layer_groups (name and member layer indexes of each Layer Group).
    """
    layout = _load_layout(path, layers, groups)
    return {
        "title1": layout.title1,
        "title2": layout.title2,
        "version": layout.version,
        "scale": layout.scale,
        "room_width_inches": layout.room_width,
        "room_height_inches": layout.room_height,
        "room_width_feet": round(layout.room_width / 12, 2),
        "room_height_feet": round(layout.room_height / 12, 2),
        "room_area_sqft": round((layout.room_width / 12) * (layout.room_height / 12), 1),
        "track_counts": layout.track_counts(),
        "total_tracks": len(layout.tracks),
        "layers": {
            str(idx): {"name": li.name, "visible": li.visible}
            for idx, li in sorted(layout.layers.items())
        },
        "layer_group_count": len(layout.layer_groups),
        "layer_groups": [
            {"name": g.name, "layers": g.layers} for g in layout.layer_groups
        ],
    }


@mcp.tool()
def get_layer_groups(path: str) -> list[dict]:
    """List the layout's Layer Groups and the layers in each.

    Layer Groups are named sets of layers defined in XTrkCAD's Manage Layer
    Groups dialog (layout files of VERSION 13 and later). Their names can be
    passed as groups=[...] to the report tools to limit a report to those
    layers, for example one railroad of several in the same file.

    Args:
        path: Path to a .xtc or .xtce file.

    Returns:
        List of {"name", "layers": [{"index", "name"}]} in file order.
    """
    layout = parse_file(_resolve_plan(path))
    return [
        {
            "name": g.name,
            "layers": [
                {"index": idx,
                 "name": layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"}
                for idx in g.layers
            ],
        }
        for g in layout.layer_groups
    ]


@mcp.tool()
def get_track_objects(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """Return all track objects in a layout with positions, connections, and lengths.

    Args:
        path: Path to a .xtc or .xtce file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        List of dicts, each with id, kind, layer, length_model_in, length_real_ft,
        and endpoints.
    """
    layout = _load_layout(path, layers, groups)
    result = []
    for t in layout.tracks:
        result.append(
            {
                "id": t.id,
                "kind": t.kind,
                "layer": t.layer,
                "length_model_in": round(t.length_model_inches(), 4),
                "length_real_ft": round(t.length_real_feet(), 4),
                "extra": t.extra,
                "endpoints": [
                    {
                        "x": round(ep.x, 6),
                        "y": round(ep.y, 6),
                        "angle": round(ep.angle, 6),
                        "connected_to": ep.connected_to,
                    }
                    for ep in t.endpoints
                ],
            }
        )
    return result


@mcp.tool()
def find_unconnected_endpoints(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """Find all open (unconnected) endpoints in a layout.

    Args:
        path: Path to a .xtc or .xtce file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        List of dicts with track_id, x, y, angle for each open endpoint.
    """
    layout = _load_layout(path, layers, groups)
    return [
        {
            "track_id": track_id,
            "x": round(ep.x, 6),
            "y": round(ep.y, 6),
            "angle": round(ep.angle, 6),
        }
        for track_id, ep in layout.unconnected_endpoints()
    ]


# ---------------------------------------------------------------------------
# Tools — track lengths and geometry
# ---------------------------------------------------------------------------


@mcp.tool()
def get_track_lengths(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> dict:
    """Return track lengths broken down by layer, in real feet and model inches.

    Args:
        path: Path to a .xtc or .xtce file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Dict with total lengths and a per-layer breakdown including layer name,
        total feet, turnout count, and car capacity.
    """
    layout = _load_layout(path, layers, groups)
    total_ft = layout.total_length_real_feet()
    basis = _car_basis(path)
    cpf = basis.per_model_ft(basis.for_layer(None))
    car_len_in = 12.0 / cpf

    by_layer = layout.length_by_layer()
    turnouts_by_layer = layout.turnouts_by_layer()

    layer_breakdown = {}
    for idx, ft in sorted(by_layer.items()):
        name = layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"
        layer_breakdown[str(idx)] = {
            "name": name,
            "length_real_ft": round(ft, 1),
            "length_model_in": round(ft * 12, 1),
            "turnout_count": turnouts_by_layer.get(idx, 0),
            "car_capacity": int(ft * cpf),
        }

    return {
        "scale": layout.scale,
        "car_length_model_in": round(car_len_in, 2),
        "cars_per_real_ft": round(cpf, 2),
        "total_real_ft": round(total_ft, 1),
        "total_model_in": round(total_ft * 12, 1),
        "total_car_capacity": int(total_ft * cpf),
        "total_turnouts": sum(turnouts_by_layer.values()),
        "by_layer": layer_breakdown,
    }


@mcp.tool()
def get_curve_stats(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> dict:
    """Return curve radius statistics for a layout.

    Minimum radius is critical for knowing which locomotives and passenger cars
    will operate reliably.

    Args:
        path: Path to a .xtc or .xtce file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Dict with min_radius, max_radius, mean_radius (all in model inches and
        real inches), curve count, and a histogram of radius ranges.
    """
    layout = _load_layout(path, layers, groups)
    radii = layout.curve_radii()
    if not radii:
        return {"curve_count": 0, "min_radius_in": None, "max_radius_in": None}

    min_r = min(radii)
    max_r = max(radii)
    mean_r = sum(radii) / len(radii)

    # Bucket into ranges (model inches)
    buckets: dict[str, int] = {}
    for r in radii:
        if r < 12:
            key = "< 12in"
        elif r < 18:
            key = "12–18in"
        elif r < 24:
            key = "18–24in"
        elif r < 36:
            key = "24–36in"
        else:
            key = "> 36in"
        buckets[key] = buckets.get(key, 0) + 1

    return {
        "scale": layout.scale,
        "curve_count": len(radii),
        "min_radius_model_in": round(min_r, 2),
        "max_radius_model_in": round(max_r, 2),
        "mean_radius_model_in": round(mean_r, 2),
        "radius_distribution": buckets,
    }


# ---------------------------------------------------------------------------
# Tools — Operation Density (Joe Fugate methodology, MRH Oct 2014)
# ---------------------------------------------------------------------------


_category_from_name = category_from_layer_name
_level_from_layer_name = level_from_layer_name


def _build_category_fn(
    layer_categories: dict | None,
    layout,
) -> "callable[[int], str]":
    name_to_cat: dict[str, str] = {}
    idx_to_cat: dict[int, str] = {}
    if layer_categories:
        for key, cat in layer_categories.items():
            try:
                idx_to_cat[int(key)] = cat.lower()
            except ValueError:
                name_to_cat[key.lower()] = cat.lower()
    # A Layer Group named after a category ("Mainline", "Staging", ...)
    # categorizes its member layers; the first such group wins for a layer
    # that is in several.
    group_cat: dict[int, str] = {}
    for group in layout.layer_groups:
        cat = _category_from_name(group.name)
        if cat is None:
            continue
        for idx in group.layers:
            group_cat.setdefault(idx, cat)

    def _category(layer_idx: int) -> str:
        # Precedence: explicit index, explicit name, Layer Group, then the
        # standard layer-name suffix; anything else counts as mainline.
        name = layout.layers[layer_idx].name.lower() if layer_idx in layout.layers else None
        if layer_idx in idx_to_cat:
            return idx_to_cat[layer_idx]
        if name is not None and name in name_to_cat:
            return name_to_cat[name]
        if layer_idx in group_cat:
            return group_cat[layer_idx]
        inferred = _category_from_name(name) if name is not None else None
        return inferred if inferred is not None else "mainline"

    return _category


@mcp.tool()
def get_operation_density(
    path: str,
    layer_categories: dict | None = None,
    car_length_model_in: float | None = None,
    train_length_cars: int = 6,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> dict:
    """Compute Operation Density statistics using Joe Fugate's methodology (MRH Oct 2014).

    Formulas:
      max_cars   = 0.8 × (storage_cars + service_car_spots + staging_cars
                          + passing_cars / 2)
      cars_moved = 0.4 × (staging_cars × 2 + passing_cars + connecting_cars)
      max_to_main_pct = max_cars / mainline_cars × 100

    Args:
        path: Path to a .xtc or .xtce file.
        layer_categories: Optional dict mapping layer index (as string) or layer
            name to a category. Valid categories: "mainline", "staging",
            "storage", "service", "passing", "connecting", "scenery", "ignore".
            Uncategorized layers default to "mainline".
            Example: {"0": "mainline", "1": "staging", "4": "storage"}.
        car_length_model_in: Override car length in model inches. Defaults to
            the railroad's car_length note field (spec 4.1) when the layout has one,
            else Fugate's published factor for the layout's scale (HO=6in, N=3in, etc.)
        train_length_cars: Assumed train length in cars for estimating train count
            (default 6). Does not affect max_cars or cars_moved formulas.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    service_car_spots are the car_spots of facility notes whose track the
    by-layer count doesn't already include as storage, staging or passing
    (spec v1.1, 9.1): a coal trestle or repair track on a Service layer.

    Returns:
        Dict with room info, track by category, by_level breakdown, and
        operations sub-dict with max_cars, cars_moved_per_session,
        max_to_main_pct, max_to_main_label, estimated_trains and
        service_car_spots. With convention notes on the layout, also
        industries_and_yards (car spots against track capacity per
        industry, yards, storage tracks, totals) and service (facilities,
        their car_spots, which count, which don't); both None without
        notes.
        by_level groups totals by physical level parsed from layer names
        (e.g. "L1-Main" → level "1"); layers without a standard prefix
        appear under level "0".
    """
    layout = _load_layout(path, layers, groups)
    scale = layout.scale

    basis = _car_basis(path)
    cpf = basis.per_model_ft(basis.for_layer(None))
    if car_length_model_in is not None:
        cpf = 12.0 / car_length_model_in
    else:
        car_length_model_in = 12.0 / cpf

    _category = _build_category_fn(layer_categories, layout)

    cat_ft: dict[str, float] = {}
    cat_turnouts: dict[str, int] = {}
    # level_data[level_str][cat] = {"ft": float, "turnouts": int}
    level_data: dict[str, dict[str, dict]] = {}

    for t in layout.tracks:
        cat = _category(t.layer)
        if cat in {"ignore", "scenery"}:
            continue
        ft = t.length_real_feet()
        is_turnout = t.kind == "TURNOUT"

        cat_ft[cat] = cat_ft.get(cat, 0.0) + ft
        if is_turnout:
            cat_turnouts[cat] = cat_turnouts.get(cat, 0) + 1

        layer_name = layout.layers[t.layer].name if t.layer in layout.layers else ""
        lv = _level_from_layer_name(layer_name)
        lv_cats = level_data.setdefault(lv, {})
        lv_entry = lv_cats.setdefault(cat, {"ft": 0.0, "turnouts": 0})
        lv_entry["ft"] += ft
        if is_turnout:
            lv_entry["turnouts"] += 1

    def _cars(category: str) -> float:
        return cat_ft.get(category, 0.0) * cpf

    mainline_cars = _cars("mainline")
    passing_cars = _cars("passing")
    storage_cars = _cars("storage")
    staging_cars = _cars("staging")
    connecting_cars = _cars("connecting")

    views = note_views(layout, _category)
    service_spots = views["service"]["storage_car_spots"] if views else 0

    # Fugate formulas; facility car spots are parked cars, so storage.
    max_cars = int(0.8 * (storage_cars + service_spots + staging_cars + passing_cars / 2.0))
    cars_moved = int(0.4 * (staging_cars * 2.0 + passing_cars + connecting_cars))

    max_to_main_pct = (max_cars / mainline_cars * 100.0) if mainline_cars > 0 else 0.0
    label = max_to_main_label(max_to_main_pct)
    trains = round(cars_moved / max(train_length_cars, 1), 1)

    total_ft = sum(cat_ft.values())
    total_turnouts = sum(cat_turnouts.values())

    room_w_ft = layout.room_width / 12.0
    room_h_ft = layout.room_height / 12.0

    categories_out = {}
    for cat in sorted(cat_ft):
        ft = cat_ft[cat]
        categories_out[cat] = {
            "length_real_ft": round(ft, 1),
            "car_capacity": int(ft * cpf),
            "turnouts": cat_turnouts.get(cat, 0),
        }

    def _sort_level_key(lv: str) -> tuple:
        """Sort level keys numerically: '1' < '1H' < '2' < '0' (unassigned last)."""
        if lv == "0":
            return (9999, "")
        import re
        m = re.match(r"(\d+)([Hh]?)", lv)
        return (int(m.group(1)), m.group(2).upper()) if m else (9998, lv)

    by_level_out: dict[str, dict] = {}
    for lv in sorted(level_data, key=_sort_level_key):
        lv_cats = level_data[lv]
        lv_ft = sum(e["ft"] for e in lv_cats.values())
        lv_turnouts = sum(e["turnouts"] for e in lv_cats.values())
        lv_cats_out = {}
        for cat in sorted(lv_cats):
            e = lv_cats[cat]
            lv_cats_out[cat] = {
                "length_real_ft": round(e["ft"], 1),
                "car_capacity": int(e["ft"] * cpf),
                "turnouts": e["turnouts"],
            }
        by_level_out[lv] = {
            "length_real_ft": round(lv_ft, 1),
            "car_capacity": int(lv_ft * cpf),
            "turnouts": lv_turnouts,
            "by_category": lv_cats_out,
        }

    return {
        "title": layout.title1,
        "scale": scale,
        "car_length_model_in": round(car_length_model_in, 2),
        "cars_per_real_ft": round(cpf, 2),
        "room": {
            "width_ft": round(room_w_ft, 1),
            "height_ft": round(room_h_ft, 1),
            "area_sqft": round(room_w_ft * room_h_ft, 0),
        },
        "totals": {
            "length_real_ft": round(total_ft, 1),
            "car_capacity": int(total_ft * cpf),
            "turnout_count": total_turnouts,
        },
        "by_category": categories_out,
        "by_level": by_level_out,
        "operations": {
            "max_cars": max_cars,
            "cars_moved_per_session": cars_moved,
            "max_to_main_pct": round(max_to_main_pct, 1),
            "max_to_main_label": label,
            "assumed_train_length_cars": train_length_cars,
            "estimated_trains": trains,
            "service_car_spots": service_spots,
        },
        "industries_and_yards": views["industries_and_yards"] if views else None,
        "service": views["service"] if views else None,
        "note": (
            "Methodology: Joe Fugate, MRH Oct 2014 'Layout Design Assessment'. "
            "max_cars=0.8×(storage+facility car spots+staging+passing/2 cars). "
            "cars_moved=0.4×(staging×2+passing+connecting cars). "
            "Assign layer_categories to get meaningful category splits."
        ),
    }


@mcp.tool()
def write_operation_density_report(
    path: str,
    output_path: str,
    layer_categories: dict | None = None,
    car_length_model_in: float | None = None,
    train_length_cars: int = 6,
    format: str = "txt",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write a Fugate Operation Density report.

    Runs get_operation_density and formats the result as a human-readable
    report in Fugate's summary style.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the report.
        layer_categories: Same as get_operation_density.
        car_length_model_in: Same as get_operation_density.
        train_length_cars: Same as get_operation_density.
        format: Output format — "txt" (default), "md", or "html".
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    data = get_operation_density(path, layer_categories, car_length_model_in,
                                 train_length_cars, layers=layers, groups=groups)
    ops = data["operations"]
    room = data["room"]
    totals = data["totals"]

    lines: list[str] = [
        "OPERATION DENSITY REPORT",
        f"  Layout : {data['title']}",
        f"  Scale  : {data['scale']}",
        f"  Room   : {room['width_ft']}' × {room['height_ft']}' = {room['area_sqft']:.0f} sq ft",
        f"  Car len: {data['car_length_model_in']}\" model  ({data['cars_per_real_ft']} cars/real ft)",
        "",
        "TRACK BY CATEGORY",
    ]

    cat_order = ["mainline", "passing", "storage", "staging", "connecting", "service"]
    shown: set[str] = set()
    for cat in cat_order:
        if cat in data["by_category"]:
            info = data["by_category"][cat]
            lines.append(
                f"  {cat:12s}: {info['length_real_ft']:7.1f} ft"
                f"  {info['car_capacity']:4d} cars"
                f"  {info['turnouts']:3d} turnouts"
            )
            shown.add(cat)
    for cat, info in sorted(data["by_category"].items()):
        if cat not in shown:
            lines.append(
                f"  {cat:12s}: {info['length_real_ft']:7.1f} ft"
                f"  {info['car_capacity']:4d} cars"
                f"  {info['turnouts']:3d} turnouts"
            )
    lines += [
        f"  {'TOTAL':12s}: {totals['length_real_ft']:7.1f} ft"
        f"  {totals['car_capacity']:4d} cars"
        f"  {totals['turnout_count']:3d} turnouts",
        "",
        "TRACK BY LEVEL",
    ]
    for lv, lv_info in data["by_level"].items():
        lv_label = f"Level {lv}" if lv != "0" else "Unassigned"
        lines.append(
            f"  {lv_label} — {lv_info['length_real_ft']:.1f} ft"
            f"  {lv_info['car_capacity']} cars"
            f"  {lv_info['turnouts']} turnouts"
        )
        for cat in cat_order:
            if cat in lv_info["by_category"]:
                ci = lv_info["by_category"][cat]
                lines.append(
                    f"    {cat:12s}: {ci['length_real_ft']:7.1f} ft"
                    f"  {ci['car_capacity']:4d} cars"
                    f"  {ci['turnouts']:3d} turnouts"
                )
        for cat, ci in sorted(lv_info["by_category"].items()):
            if cat not in cat_order:
                lines.append(
                    f"    {cat:12s}: {ci['length_real_ft']:7.1f} ft"
                    f"  {ci['car_capacity']:4d} cars"
                    f"  {ci['turnouts']:3d} turnouts"
                )
    lines += [
        "",
        "OPERATION DENSITY (Joe Fugate, MRH Oct 2014)",
        f"  Max cars (0.8×storage+staging+passing/2):  {ops['max_cars']}",
        f"  Cars moved/session (0.4×staging×2+pass+conn): {ops['cars_moved_per_session']}",
        f"  Max-to-main ratio: {ops['max_to_main_pct']:.1f}%  → {ops['max_to_main_label']}",
        f"  Est. trains (@ {ops['assumed_train_length_cars']} cars/train): {ops['estimated_trains']}",
    ]
    sections = view_sections(data)
    for heading, blocks in sections:
        lines += ["", heading.upper()]
        for block in blocks:
            if block[0] == "table":
                lines += txt_table(block[1], block[2])
            else:
                lines.append(f"  {block[1]}")
    lines += [
        "",
        f"Note: {data['note']}",
    ]

    out = _resolve_plan(output_path)
    format = _resolve_format(output_path, format)
    if format == "txt":
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    else:
        # Rebuild as MD/HTML
        cat_order = ["mainline", "passing", "storage", "staging", "connecting", "service"]
        ordered_cats = [c for c in cat_order if c in data["by_category"]]
        ordered_cats += [c for c in sorted(data["by_category"]) if c not in ordered_cats]
        tbl_rows = [
            [cat,
             f"{data['by_category'][cat]['length_real_ft']:.1f}",
             str(data['by_category'][cat]['car_capacity']),
             str(data['by_category'][cat]['turnouts'])]
            for cat in ordered_cats
        ]
        tbl_rows.append(["**TOTAL**",
                         f"**{totals['length_real_ft']:.1f}**",
                         f"**{totals['car_capacity']}**",
                         f"**{totals['turnout_count']}**"])
        tbl_hdrs = ["Category", "Track (ft)", "Cars", "Turnouts"]

        title = f"Operation Density Report: {data['title']}"
        # Build per-level flat table rows: Level | Category | ft | Cars | Turnouts
        lv_tbl_rows = []
        for lv, lv_info in data["by_level"].items():
            lv_label = f"Level {lv}" if lv != "0" else "Unassigned"
            for cat in [c for c in cat_order if c in lv_info["by_category"]] + \
                       [c for c in sorted(lv_info["by_category"]) if c not in cat_order]:
                ci = lv_info["by_category"][cat]
                lv_tbl_rows.append([
                    lv_label, cat,
                    f"{ci['length_real_ft']:.1f}",
                    str(ci["car_capacity"]),
                    str(ci["turnouts"]),
                ])
            lv_tbl_rows.append([
                f"**{lv_label} Total**", "",
                f"**{lv_info['length_real_ft']:.1f}**",
                f"**{lv_info['car_capacity']}**",
                f"**{lv_info['turnouts']}**",
            ])
        lv_tbl_hdrs = ["Level", "Category", "Track (ft)", "Cars", "Turnouts"]

        if format == "md":
            md: list[str] = [
                f"# {title}", "",
                f"**Scale:** {data['scale']}  |  "
                f"**Room:** {room['width_ft']}′ × {room['height_ft']}′ = {room['area_sqft']:.0f} sq ft  |  "
                f"**Date:** {datetime.date.today()}", "",
                "## Track by Category", "",
            ]
            md += _md_table(tbl_hdrs, tbl_rows)
            md += ["", "## Track by Level", ""]
            md += _md_table(lv_tbl_hdrs, lv_tbl_rows)
            md += [
                "", "## Operation Density (Joe Fugate, MRH Oct 2014)", "",
                f"| Metric | Value |",
                f"|---|---|",
                f"| Max cars | **{ops['max_cars']}** |",
                f"| Cars moved / session | **{ops['cars_moved_per_session']}** |",
                f"| Max-to-main ratio | **{ops['max_to_main_pct']:.1f}%** → {ops['max_to_main_label']} |",
                f"| Estimated trains | {ops['estimated_trains']} (@ {ops['assumed_train_length_cars']} cars) |",
            ]
            for heading, blocks in sections:
                md += ["", f"## {heading}"]
                for block in blocks:
                    md.append("")
                    if block[0] == "table":
                        md += _md_table(block[1], block[2])
                    else:
                        md.append(block[1])
            md += ["", f"> {data['note']}"]
            out.write_text("\n".join(md) + "\n", encoding="utf-8")
        else:  # html
            html_tbl = _html_table(tbl_hdrs, tbl_rows)
            metrics = _html_table(
                ["Metric", "Value"],
                [["Max cars", f"<strong>{ops['max_cars']}</strong>"],
                 ["Cars moved / session", f"<strong>{ops['cars_moved_per_session']}</strong>"],
                 ["Max-to-main ratio",
                  f"<strong>{ops['max_to_main_pct']:.1f}%</strong> → {ops['max_to_main_label']}"],
                 ["Estimated trains",
                  f"{ops['estimated_trains']} (@ {ops['assumed_train_length_cars']} cars)"]],
            )
            lv_html_tbl = _html_table(lv_tbl_hdrs, lv_tbl_rows)
            body = (
                f"<h1>{title}</h1>"
                f"<p><strong>Scale:</strong> {data['scale']} &nbsp;|&nbsp; "
                f"<strong>Room:</strong> {room['width_ft']}′ × {room['height_ft']}′ = "
                f"{room['area_sqft']:.0f} sq ft &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p>"
                f"<h2>Track by Category</h2>{html_tbl}"
                f"<h2>Track by Level</h2>{lv_html_tbl}"
                f"<h2>Operation Density (Joe Fugate, MRH Oct 2014)</h2>{metrics}"
            )
            for heading, blocks in sections:
                body += f"<h2>{heading}</h2>"
                for block in blocks:
                    if block[0] == "table":
                        body += _html_table(block[1], [[html.escape(c) for c in r]
                                                       for r in block[2]])
                    else:
                        body += f"<p>{html.escape(block[1])}</p>"
            body += f"<p><em>{data['note']}</em></p>"
            out.write_text(_html_page(title, body), encoding="utf-8")
    return f"Report written to {out}"


# ---------------------------------------------------------------------------
# Layer management tools
# ---------------------------------------------------------------------------


@mcp.tool()
def add_track_layers(path: str, levels: int | None = None) -> dict:
    """Add standard Fugate track-type layers to an existing .xtc layout file.

    Injects Ln-Main, Ln-Passing, Ln-Storage, Ln-Staging, Ln-Connecting, and
    Ln-Service layers for each physical level. Safe to run at any stage of
    track design — existing track objects and layer IDs are never modified.
    Layers already present by name are skipped.

    New layer IDs are assigned starting from max_existing_id + 1, so there
    is no risk of collision with hand-built or previously edited files.

    Also adds the category Layer Groups the convention check and the reports
    read (Mainline, Passing, Storage, Staging, Connecting, Service), each
    holding its L<n>- layers, as generate_layout does; a group the layout
    already has is left alone. A file older than version 13 gets no groups
    (XTrkCAD writes them from 5.x on): save it in XTrkCAD first. The result
    lists groups_added, and a notice when none could be added.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (absolute or relative to
              XTRKCAD_PLANS_DIR).
        levels: Number of physical levels to add layers for. If omitted,
                detected automatically from the highest Ln- prefix found
                in existing layer names (minimum 1).

    Returns:
        Dict with output_path, backup_path, added (layer names inserted),
        and already_present (layer names that were already there).
    """
    import re
    from xtrkcad_mcp.generator import (_TRACK_COLORS, _TRACK_TYPES, _TYPE_GROUP_NAMES,
                                       _version_backup)

    p = _resolve_plan(path)
    layout = parse_file(p)

    # Detect level count from existing Ln-* names if not provided
    if levels is None:
        max_lv = 0
        for layer in layout.layers.values():
            m = re.match(r"^[Ll](\d+)", layer.name)
            if m:
                max_lv = max(max_lv, int(m.group(1)))
        levels = max(max_lv, 1)

    existing_names = {layer.name for layer in layout.layers.values()}
    max_id = max(layout.layers.keys()) if layout.layers else 0

    # Classify each standard layer as missing or present
    to_add: list[tuple[int, str]] = []   # (level, name)
    already_present: list[str] = []
    for lv in range(1, levels + 1):
        for t_name in _TRACK_TYPES:
            name = f"L{lv}-{t_name}"
            if name in existing_names:
                already_present.append(name)
            else:
                to_add.append((lv, name))

    # Build new LAYERS lines; IDs are strictly additive
    def _lv_color(lv: int) -> int:
        return _TRACK_COLORS[lv - 1] if lv <= len(_TRACK_COLORS) else 0

    new_layer_lines: list[str] = []
    added_names: list[str] = []
    next_id = max_id + 1
    for lv, name in to_add:
        new_layer_lines.append(
            f'LAYERS {next_id} 1 0 1 {_lv_color(lv)} 0 0 0 0 "{name}" '
            f'1 0 0.000000 0.000000 0.000000 0.000000 0.000000'
        )
        added_names.append(name)
        next_id += 1

    # The category Layer Groups (Mainline, Passing, ...) the check and the
    # reports read, as generate_layout makes them: one per track type, its
    # L<n>- layers as members. A group the layout already has is left alone.
    # XTrkCAD reads LAYERGROUP records from file version 13 on.
    name_to_id = {layer.name: idx for idx, layer in layout.layers.items()}
    for i, (_lv, name) in enumerate(to_add):
        name_to_id[name] = max_id + 1 + i
    existing_groups = {g.name for g in layout.layer_groups}
    next_group = max((g.index for g in layout.layer_groups), default=-1) + 1
    group_lines: list[str] = []
    groups_added: list[str] = []
    notice = ""
    if layout.param_version and layout.param_version < 13:
        notice = ("No Layer Groups added: this file's version is older than 13. Save it in "
                  "XTrkCAD 5.4 first, then run add_track_layers again for the groups.")
    else:
        for t_name in _TRACK_TYPES:
            group = _TYPE_GROUP_NAMES.get(t_name, t_name)
            if group in existing_groups:
                continue
            members = [name_to_id[f"L{lv}-{t_name}"] for lv in range(1, levels + 1)]
            group_lines.append(f'LAYERGROUP DEFINE {next_group} "{group}"')
            group_lines.append(f'LAYERGROUP MEMBERS {next_group} '
                               f'"{";".join(str(m + 1) for m in members)}"')
            groups_added.append(group)
            next_group += 1

    if not to_add and not group_lines:
        return {
            "output_path": str(p),
            "backup_path": None,
            "added": [],
            "already_present": already_present,
            "groups_added": [],
            "notice": notice,
        }

    # Insert new LAYERS lines just before LAYERS CURRENT
    file_lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    insert_at = next(
        (i for i, ln in enumerate(file_lines) if ln.strip().startswith("LAYERS CURRENT")),
        None,
    )
    if insert_at is None:
        # Fallback: after the last existing LAYERS line
        insert_at = next(
            (i + 1 for i in range(len(file_lines) - 1, -1, -1)
             if file_lines[i].startswith("LAYERS")),
            len(file_lines),
        )

    updated = file_lines[:insert_at] + new_layer_lines + file_lines[insert_at:]
    if group_lines:
        # After the last LAYERGROUP record, else after LAYERS CURRENT, where
        # XTrkCAD writes them.
        at = next((i + 1 for i in range(len(updated) - 1, -1, -1)
                   if updated[i].startswith("LAYERGROUP")), None)
        if at is None:
            at = next((i + 1 for i, ln in enumerate(updated)
                       if ln.strip().startswith("LAYERS CURRENT")), insert_at + len(new_layer_lines))
        updated = updated[:at] + group_lines + updated[at:]
    backup = _version_backup(p)
    p.write_text("\n".join(updated) + "\n", encoding="utf-8")

    return {
        "output_path": str(p),
        "backup_path": str(backup) if backup else None,
        "added": added_names,
        "already_present": already_present,
        "groups_added": groups_added,
        "notice": notice,
    }


@mcp.tool()
def rename_layers(path: str, mapping: dict) -> dict:
    """Rename layers in an existing .xtc layout file by name or index.

    Renames the name string of matching LAYERS records in-place. Layer IDs
    and all track object references are unchanged — only the display name is
    updated. After renaming to standard Fugate names (e.g. 'L1-Staging'),
    get_operation_density will auto-categorize them without needing an
    explicit layer_categories argument.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (absolute or relative to
              XTRKCAD_PLANS_DIR).
        mapping: Dict of {old_name_or_index: new_name} pairs. A key is
                 treated as a layer index when it parses as an int and that
                 index exists; otherwise it is matched by current name.
                 Index keys are required to disambiguate layers that share
                 the same (e.g. blank) name.
                 Example: {"My Yard": "L1-Staging", "15": "L1-CO-Main"}

    Returns:
        Dict with output_path, backup_path, renamed (list of old→new pairs
        that were applied), and not_found (keys not present in the file).
    """
    from xtrkcad_mcp.generator import _version_backup

    p = _resolve_plan(path)
    layout = parse_file(p)

    # Build lookup: existing layer name → layer ID (last one wins on duplicates)
    name_to_id = {layer.name: layer.index for layer in layout.layers.values()}

    renamed: list[dict] = []
    not_found: list[str] = []
    id_to_newname: dict[int, str] = {}
    for key, new_name in mapping.items():
        layer_id: int | None = None
        try:
            candidate = int(key)
            if candidate in layout.layers:
                layer_id = candidate
        except (TypeError, ValueError):
            pass
        if layer_id is None and key in name_to_id:
            layer_id = name_to_id[key]
        if layer_id is None:
            not_found.append(key)
            continue
        id_to_newname[layer_id] = new_name
        renamed.append({"from": layout.layers[layer_id].name, "to": new_name, "id": layer_id})

    if not renamed:
        return {
            "output_path": str(p),
            "backup_path": None,
            "renamed": [],
            "not_found": not_found,
        }

    # Apply renames to raw file lines — replace quoted name on each LAYERS line,
    # matched by the line's own index field (robust to duplicate/blank names).
    file_lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    updated_lines: list[str] = []
    for line in file_lines:
        parts = line.split(None, 2)
        if line.startswith("LAYERS") and len(parts) >= 2 and parts[1] != "CURRENT":
            try:
                line_idx = int(parts[1])
            except ValueError:
                line_idx = None
            if line_idx in id_to_newname:
                q2 = line.rfind('"')
                q1 = line.rfind('"', 0, q2)
                if q1 >= 0 and q2 > q1:
                    line = line[:q1 + 1] + id_to_newname[line_idx] + line[q2:]
        updated_lines.append(line)

    backup = _version_backup(p)
    p.write_text("\n".join(updated_lines) + "\n", encoding="utf-8")

    return {
        "output_path": str(p),
        "backup_path": str(backup) if backup else None,
        "renamed": renamed,
        "not_found": not_found,
    }


def _save_note_edit(p: Path, edit, dry_run: bool, extra: dict | None = None) -> dict:
    """Save a note edit (unless refused or a dry run) and say what happened."""
    from xtrkcad_mcp.generator import _version_backup

    backup = None
    written = False
    if not edit.errors and not dry_run:
        backup = _version_backup(p)
        p.write_text("\n".join(edit.lines) + "\n", encoding="utf-8")
        written = True
    result = {
        "written": written,
        "path": str(p),
        "backup_path": str(backup) if backup else None,
        "note_id": edit.note_id,
        "line": edit.line,
        "errors": edit.errors,
        "findings": [] if edit.errors else edit.findings,
    }
    result.update(extra or {})
    return result


@mcp.tool()
def write_json_note(
    path: str,
    note: dict | str,
    track_id: int | None = None,
    at: list[float] | None = None,
    layer: str | int | None = None,
    dry_run: bool = False,
) -> dict:
    """Write a convention note (a JSON Note) into a layout file.

    The note goes on its track: on the track given by track_id, at the point
    of the track nearest ``at`` (or the track's middle), and on the track's
    own layer, so it can't land beside its track or on another layer.
    Railroad and subdivision notes have no position: give ``layer`` (name or
    index) and ``at`` instead, or leave both out (layer 0 at 0, 0).

    Checked first with the convention check: a note that breaks a rule of
    its own (unknown kind, no id, a field of the wrong type, an id already
    used, a station off the main, ...) is refused and the file is left
    alone. Rules that need other notes (a station not written yet, the
    mileposts) don't stop the write; whatever the check finds new is listed
    in findings. Backs up the file (name_vN.xtc) before saving.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (absolute or relative to
              XTRKCAD_PLANS_DIR). A .xtce archive is refused: save it as
              .xtc first.
        note: The note, as an object or JSON text, e.g.
              {"kind": "station", "id": "AL", "name": "Alder"}.
        track_id: The track the note goes on (get_track_objects lists
              them). Needed for every kind but railroad and subdivision.
        at: [x, y] in layout inches: where along the track.
        layer: Only for a note without a track.
        dry_run: Check and show the record without writing it.

    Returns:
        {"written", "path", "backup_path", "note_id", "line" (the NOTE
        record), "errors" (why it was refused), "findings" (new check
        issues, as check_conventions gives them)}
    """
    from xtrkcad_mcp.note_writer import write_note

    p = _resolve_plan(path)
    return _save_note_edit(p, write_note(p, note, track_id, at, layer), dry_run)


@mcp.tool()
def suggest_categories(
    path: str,
    write: bool = False,
    overrides: dict | None = None,
    detail: bool = False,
) -> dict:
    """Suggest a track category for every track, from the track alone, and
    move the tracks onto the category layers.

    For a layout whose layers are by area, deck or line section, main,
    sidings and spurs together. The main is the longest way through the
    track a train can run without reversing, leaving a turnout by its
    diverging route only where the line goes that way; passing track joins
    the main at both ends close together; connecting track joins it far
    apart, or loops back; dead-end track is storage (spurs, yard tracks);
    a turntable and the tracks ending at it are service. Staging stands for
    the rest of the world, so it is only ever the user's choice: dead-end
    track on a layer whose name says staging, or an override. Track not
    connected to the main is listed under by_hand. Questions lists what the
    track can't tell: a yard at an end of the main may be staging.

    Without ``write`` nothing changes: show the proposal to the user first.
    With ``write``, every track goes onto L<n>-<Category> (L1 unless its
    layer is already an L<n>- layer); the layers and the category Layer
    Groups are added first if missing (add_track_layers). The file is
    backed up once. A note moves with the track it sits on; other objects
    (structures, scenery) stay where they are.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file.
        write: Move the tracks onto the category layers.
        overrides: Category by track id, applied before the write, e.g.
                   {"412": "staging", "88": "keep"}; "keep" leaves a track
                   on its layer. Categories: main, passing, connecting,
                   staging, storage, service. Tracks in by_hand move only
                   with an override.
        detail: Also list each category's track ids. Left out by default:
                on a big layout a category has hundreds of tracks.

    Returns:
        {"categories": {category: {"count", "length_ft", "why", and with
        detail "track_ids"}}, "main_ends" (the main's first and last track),
        "questions", "by_hand", and with write: "moved", "notes_moved",
        "layers_added", "backup_path", "notice"}
    """
    from xtrkcad_mcp.categories import (CATEGORIES, move_notes, move_tracks, propose,
                                        reasons, target_layer_name, track_level)
    from xtrkcad_mcp.conventions import SNAP_ERROR, track_distance
    from xtrkcad_mcp.generator import _version_backup

    p = _resolve_plan(path)
    if p.suffix.lower() == ".xtce":
        return {"error": f"{p.name}: a .xtce archive can't be edited by the tools; "
                         "save it as .xtc in XTrkCAD first."}
    if not p.exists():
        return {"error": f"No file {p}"}
    layout = parse_file(p)
    proposal = propose(layout)
    chosen = dict(proposal.category)
    bad = []
    for key, value in (overrides or {}).items():
        try:
            tid = int(key)
        except (TypeError, ValueError):
            bad.append(f"{key}: not a track id")
            continue
        if not any(t.id == tid for t in layout.tracks):
            bad.append(f"{key}: no such track")
        elif value == "keep":
            chosen.pop(tid, None)
        elif value in CATEGORIES:
            chosen[tid] = value
        else:
            bad.append(f"{key}: {value!r} is not a category")
    if bad:
        return {"error": "Overrides not understood: " + "; ".join(bad)}

    by_id = {t.id: t for t in layout.tracks}
    why = reasons()
    result: dict = {
        "categories": {},
        "main_ends": [proposal.main[0], proposal.main[-1]] if proposal.main else [],
        "questions": proposal.questions,
        "by_hand": proposal.by_hand,
    }
    for category in CATEGORIES:
        ids = sorted(t for t, c in chosen.items() if c == category)
        if not ids:
            continue
        inches = sum(by_id[t].length_model_inches() for t in ids)
        reason = why[category]
        if category == "staging" and proposal.staging_layers:
            reason += "; on " + ", ".join(f"'{n}'" for n in sorted(proposal.staging_layers))
        result["categories"][category] = {
            "count": len(ids),
            "length_ft": round(inches / 12.0, 1),
            "why": reason,
        }
        if detail:
            result["categories"][category]["track_ids"] = ids
    if not write:
        return result

    levels = max((track_level(layout, by_id[t]) for t in chosen), default=1)
    names = {info.name for info in layout.layers.values()}
    wanted = {target_layer_name(layout, by_id[t], c) for t, c in chosen.items()}
    backup = None
    added: list[str] = []
    notice = ""
    if wanted - names:
        added_result = add_track_layers(str(p), levels=levels)
        added = added_result["added"]
        backup = added_result["backup_path"]
        notice = added_result.get("notice", "")
        layout = parse_file(p)
        by_id = {t.id: t for t in layout.tracks}
    index = {info.name: idx for idx, info in layout.layers.items()}
    moves = {t: index[target_layer_name(layout, by_id[t], c)] for t, c in chosen.items()}
    # A note goes with the track it sits on, so it stays on its track's layer.
    note_moves = {}
    for note in layout.notes:
        near = min((t for t in layout.tracks if t.layer == note.layer),
                   key=lambda t: track_distance(t, note.x, note.y), default=None)
        if (near is not None and near.id in moves
                and track_distance(near, note.x, note.y) <= SNAP_ERROR):
            note_moves[note.id] = moves[near.id]
    lines, moved = move_tracks(p.read_text(encoding="utf-8", errors="replace").splitlines(), moves)
    lines, notes_moved = move_notes(lines, note_moves)
    if moved or notes_moved:
        if backup is None:
            backup = _version_backup(p)
            backup = str(backup) if backup else None
        p.write_text("\n".join(lines) + "\n", encoding="utf-8")
    result.update({"moved": moved, "notes_moved": notes_moved, "layers_added": added,
                   "backup_path": backup, "notice": notice})
    return result


@mcp.tool()
def suggest_notes(
    path: str,
    write: list[int] | None = None,
    edits: dict | None = None,
) -> dict:
    """Suggest convention notes from the track, and write the ones chosen.

    Reads the layout's topology: a passing siding is a station (a station
    note on the main between its switches); an off-main storage spur with
    one dead end an industry (for the nearest station); storage tracks
    side by side a yard (a yard_track note on each); staging tracks a
    staging location and its tracks. Service track is listed under by_hand:
    its facility type only you know. Track that already has a note, and a
    siding with a station note, are left out.

    Ids are placeholders (STATION_1, INDUSTRY_1, YARD_1, ...): rename them
    with ``edits``. Without ``write`` nothing changes: show the candidates
    to the user first. With ``write``, the chosen candidates are written as
    write_json_note writes them, with its checks, in one save with one
    backup; a refused one is reported and the rest still written.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file.
        write: Candidate numbers to write, e.g. [1, 2, 4].
        edits: Changes by candidate number, e.g. {"1": {"id": "AL",
               "name": "Alder"}, "4": {"function": "arrival_departure"}};
               null removes a field. A station renamed here is renamed in
               the candidates that refer to it.

    Returns:
        {"candidates": [{"number", "kind", "reason", "track_id", "at",
        "note"}], "by_hand", "skipped", and with write: "written" (numbers),
        "refused" ({number: errors}), "findings" (check_conventions'
        issues after the write), "backup_path"}
    """
    from xtrkcad_mcp.generator import _version_backup
    from xtrkcad_mcp.note_writer import read_layout_lines, write_note
    from xtrkcad_mcp.suggest import apply_edits, suggest

    p = _resolve_plan(path)
    lines, layout, err = read_layout_lines(p)
    if err:
        return {"candidates": [], "by_hand": [], "skipped": [], "errors": [err]}
    found = suggest(layout)
    notes = apply_edits(found.candidates, edits or {})
    result = {
        "candidates": [dict(c.as_dict(i), note=notes[i - 1])
                       for i, c in enumerate(found.candidates, 1)],
        "by_hand": found.by_hand,
        "skipped": found.skipped,
    }
    if not write:
        return result
    written, refused = [], {}
    for number in write:
        if not 1 <= int(number) <= len(notes):
            refused[str(number)] = [f"No candidate {number}"]
            continue
        cand = found.candidates[int(number) - 1]
        edit = write_note(p, notes[int(number) - 1], cand.track_id, list(cand.at), lines=lines)
        if edit.errors:
            refused[str(number)] = edit.errors
            continue
        lines = edit.lines
        written.append(int(number))
    backup = None
    if written:
        backup = _version_backup(p)
        p.write_text("\n".join(lines) + "\n", encoding="utf-8")
    from xtrkcad_mcp.conventions import check_conventions as _check
    issues = _check(parse_file(p)) if written else []
    result.update({
        "written": written,
        "refused": refused,
        "backup_path": str(backup) if backup else None,
        "findings": [i.as_dict() for i in issues],
    })
    return result


@mcp.tool()
def update_json_note(
    path: str,
    note_id: int,
    changes: dict,
    track_id: int | None = None,
    at: list[float] | None = None,
    layer: str | int | None = None,
    dry_run: bool = False,
) -> dict:
    """Change a convention note's fields, or move it.

    ``changes`` sets fields; a field set to null is removed. With track_id
    the note moves onto that track (and its layer); with only ``at`` it
    moves along the track it is on now. Checked like write_json_note: a
    change that breaks the note's own rules is refused. Notes that aren't
    convention notes (no known kind) are left alone. Backs up the file.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file.
        note_id: The note's object id (check_conventions gives it as
                 note_id).
        changes: {field: value}, e.g. {"name": "Alder Creek", "ref_tag": null}.
        track_id, at, layer: Where to move it, as in write_json_note.
        dry_run: Check and show the record without writing it.

    Returns:
        As write_json_note.
    """
    from xtrkcad_mcp.note_writer import update_note

    p = _resolve_plan(path)
    return _save_note_edit(p, update_note(p, note_id, changes, track_id, at, layer), dry_run)


@mcp.tool()
def remove_json_note(path: str, note_id: int, dry_run: bool = False) -> dict:
    """Remove a convention note from a layout file.

    Only a JSON Note with a known kind is removed; any other note is left
    alone. Backs up the file first. findings lists what the check finds
    new without the note (an industry whose station was removed, ...).

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file.
        note_id: The note's object id.
        dry_run: Check without writing.

    Returns:
        As write_json_note, plus "removed": the note's JSON.
    """
    from xtrkcad_mcp.note_writer import remove_note

    p = _resolve_plan(path)
    edit, removed = remove_note(p, note_id)
    return _save_note_edit(p, edit, dry_run, {"removed": removed})


# ---------------------------------------------------------------------------
# Report format helpers
# ---------------------------------------------------------------------------

_EXT_FORMAT = {".html": "html", ".htm": "html", ".md": "md", ".json": "json"}


def _resolve_format(output_path: str, explicit: str) -> str:
    """Return explicit format if given (non-default), else infer from file extension."""
    if explicit != "txt":
        return explicit
    suffix = Path(output_path).suffix.lower()
    return _EXT_FORMAT.get(suffix, "txt")


def _md_table(headers: list[str], rows: list[list[str]]) -> list[str]:
    """Build a GitHub-flavoured Markdown table, returning one line per row."""
    widths = [
        max(len(h), max((len(r[i]) for r in rows), default=0))
        for i, h in enumerate(headers)
    ]
    def row_line(cells: list[str]) -> str:
        return "| " + " | ".join(c.ljust(w) for c, w in zip(cells, widths)) + " |"
    sep = ["-" * w for w in widths]
    return [row_line(headers), row_line(sep)] + [row_line(r) for r in rows]


def _html_table(headers: list[str], rows: list[list[str]],
                row_class_fn=None) -> str:
    """Build an HTML table string. row_class_fn(row) → optional CSS class for <tr>."""
    ths = "".join(f"<th>{h}</th>" for h in headers)
    body_rows = []
    for r in rows:
        cls = f' class="{row_class_fn(r)}"' if row_class_fn else ""
        tds = "".join(f"<td>{c}</td>" for c in r)
        body_rows.append(f"<tr{cls}>{tds}</tr>")
    return f"<table><thead><tr>{ths}</tr></thead><tbody>{''.join(body_rows)}</tbody></table>"


def _html_page(title: str, body: str) -> str:
    """Wrap body HTML in a minimal styled standalone page."""
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>{title}</title>
<style>
body{{font-family:sans-serif;max-width:960px;margin:2em auto;color:#222}}
h1{{border-bottom:2px solid #555;padding-bottom:.3em}}
h2{{border-bottom:1px solid #ccc;padding-bottom:.2em;margin-top:1.6em}}
table{{border-collapse:collapse;width:100%;margin:.8em 0}}
th,td{{border:1px solid #ccc;padding:5px 10px;text-align:left}}
th{{background:#f4f4f4;font-weight:bold}}
tr.pass td:last-child{{color:#267326;font-weight:bold}}
tr.marginal td:last-child{{color:#7a5200;font-weight:bold}}
tr.fail td:last-child{{color:#cc2200;font-weight:bold}}
.summary{{background:#f9f9f9;border:1px solid #ddd;padding:.8em 1.2em;
          border-radius:4px;margin:1em 0}}
p{{margin:.4em 0}}
</style>
</head>
<body>
{body}
</body>
</html>"""


# ---------------------------------------------------------------------------
# Report tools — write_layout_report, write_equipment_report,
#                write_turnout_report, write_gaps_report
# ---------------------------------------------------------------------------

# Equipment minimum curve radii in HO model inches.
# Scaled to other gauges via SCALE_RATIOS: threshold × (HO_ratio / scale_ratio).
_EQUIPMENT_THRESHOLDS: list[tuple[str, float]] = [
    ("Short freight car (< 40 ft)",              15.0),
    ("Standard freight car (40–50 ft)",          18.0),
    ("Long freight car (55–60 ft flatcar)",      22.0),
    ("4-axle diesel (GP/RS-type)",               18.0),
    ("6-axle diesel (SD40/ES44)",                22.0),
    ("Small/medium steam (2-6-0, 2-8-0, 4-6-0)", 18.0),
    ("Medium steam (4-6-2, 2-8-2, 4-6-4)",      22.0),
    ("Large steam (4-8-4, 2-10-4, 4-8-2)",      24.0),
    ("Articulated steam (2-8-8-2, 4-8-8-4)",    28.0),
    ("Standard passenger car (85 ft)",           22.0),
    ("Long passenger car (Superliner)",          28.0),
]


def _near_miss_pairs(
    open_eps: list[dict], threshold: float = 0.1
) -> list[tuple[int, int]]:
    pairs = []
    for i in range(len(open_eps)):
        for j in range(i + 1, len(open_eps)):
            a, b = open_eps[i], open_eps[j]
            if math.hypot(b["x"] - a["x"], b["y"] - a["y"]) <= threshold:
                pairs.append((i, j))
    return pairs


@mcp.tool()
def write_layout_report(
    path: str,
    output_path: str,
    layer_categories: dict | None = None,
    stations_yaml: str | None = None,
    format: str = "txt",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write a full layout summary report.

    Covers layout header, track counts by type, track lengths per layer,
    curve radius analysis, (if layer_categories given) Operation Density, and
    a Validation Warnings section with ISOLATED_MAIN_TRACK / LAYER_BRIDGE_TRACK
    issues plus (if stations_yaml given) annotation completeness checks.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the report.
        layer_categories: Optional layer→category mapping (same as
            get_operation_density). Required for the OD section.
        stations_yaml: Optional path to stations.yaml. When provided the
            validation section also checks for missing STATION:/INDUSTRY: notes.
        format: Output format — "txt" (default), "md", or "html".
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    layout = _load_layout(path, layers, groups)
    _val_config = load_stations_config(_resolve_plan(stations_yaml)) if stations_yaml else None
    validation_issues = validate_layout_annotations(layout, _val_config)
    scale = layout.scale
    basis = _car_basis(path)
    cpf = basis.per_model_ft(basis.for_layer(None))
    total_ft = layout.total_length_real_feet()
    room_w = layout.room_width / 12.0
    room_h = layout.room_height / 12.0
    radii = layout.curve_radii()
    by_layer = layout.length_by_layer()
    to_by_layer = layout.turnouts_by_layer()

    lines: list[str] = [
        "LAYOUT REPORT",
        f"  Title  : {layout.title1}",
    ]
    if layout.title2:
        lines.append(f"  Subtitle: {layout.title2}")
    lines += [
        f"  Scale  : {scale}",
        f"  Room   : {room_w:.1f}' × {room_h:.1f}' = {room_w * room_h:.0f} sq ft",
        f"  Date   : {datetime.date.today()}",
        "",
        "TRACK COUNTS BY TYPE",
    ]
    for kind, count in sorted(layout.track_counts().items()):
        lines.append(f"  {kind:12s}: {count:4d}")
    lines.append(f"  {'TOTAL':12s}: {len(layout.tracks):4d}")

    lines += [
        "",
        "TRACK LENGTHS BY LAYER",
        f"  {'Lyr':>3s}  {'Name':16s}  {'Feet':>8s}  {'Cars':>6s}  {'T/O':>5s}",
        f"  {'---':>3s}  {'-'*16}  {'-'*8}  {'-'*6}  {'-'*5}",
    ]
    for idx, ft in sorted(by_layer.items()):
        name = layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"
        cars = int(ft * cpf)
        turnouts = to_by_layer.get(idx, 0)
        lines.append(f"  {idx:>3d}  {name:16s}  {ft:8.1f}  {cars:6d}  {turnouts:5d}")
    lines.append(
        f"  {'':>3s}  {'TOTAL':16s}  {total_ft:8.1f}"
        f"  {int(total_ft * cpf):6d}  {sum(to_by_layer.values()):5d}"
    )

    lines += ["", "CURVE ANALYSIS"]
    if not radii:
        lines.append("  No curves found.")
    else:
        min_r = min(radii)
        max_r = max(radii)
        mean_r = sum(radii) / len(radii)
        lines += [
            f"  Curves : {len(radii)}",
            f"  Min    : {min_r:.1f}\" model",
            f"  Max    : {max_r:.1f}\" model",
            f"  Mean   : {mean_r:.1f}\" model",
            "  Distribution:",
        ]
        for label, lo, hi in [
            ("< 9\"",   0.0,  9.0),
            ("9–18\"",  9.0, 18.0),
            ("18–24\"", 18.0, 24.0),
            ("24–36\"", 24.0, 36.0),
            ("> 36\"",  36.0, 9999.0),
        ]:
            n = sum(1 for r in radii if lo <= r < hi)
            if n:
                lines.append(f"    {label:8s}: {n:4d}")
        ho_ratio = SCALE_RATIOS.get("HO", 87.1)
        sr = SCALE_RATIOS.get(scale, 87.1)
        tight = 22.0 * ho_ratio / sr
        if min_r < tight:
            lines.append(
                f"  NOTE: minimum {min_r:.1f}\" is below tight-running threshold"
                f" {tight:.1f}\" ({scale}). Some equipment may not operate reliably."
            )

    if layer_categories is not None:
        od = get_operation_density(path, layer_categories)
        ops = od["operations"]
        lines += ["", "OPERATION DENSITY (Joe Fugate, MRH Oct 2014)"]
        cat_order = ["mainline", "passing", "storage", "staging", "connecting", "service"]
        shown: set[str] = set()
        for cat in cat_order:
            if cat in od["by_category"]:
                info = od["by_category"][cat]
                lines.append(
                    f"  {cat:12s}: {info['length_real_ft']:7.1f} ft"
                    f"  {info['car_capacity']:4d} cars"
                    f"  {info['turnouts']:3d} turnouts"
                )
                shown.add(cat)
        for cat, info in sorted(od["by_category"].items()):
            if cat not in shown:
                lines.append(
                    f"  {cat:12s}: {info['length_real_ft']:7.1f} ft"
                    f"  {info['car_capacity']:4d} cars"
                    f"  {info['turnouts']:3d} turnouts"
                )
        lines += [
            f"  Max cars    : {ops['max_cars']}",
            f"  Cars moved  : {ops['cars_moved_per_session']}",
            f"  Max-to-main : {ops['max_to_main_pct']:.1f}%  → {ops['max_to_main_label']}",
            f"  Est. trains : {ops['estimated_trains']} (@ {ops['assumed_train_length_cars']} cars)",
        ]

    # Validation warnings section (always appended)
    lines += ["", "VALIDATION WARNINGS"]
    if not validation_issues:
        lines.append("  No issues found.")
    else:
        errors   = [i for i in validation_issues if i.severity == "error"]
        warnings = [i for i in validation_issues if i.severity == "warning"]
        if errors:
            lines.append(f"  ERRORS ({len(errors)}):")
            for issue in errors:
                lines.append(f"    [{issue.code}] {issue.message}")
        if warnings:
            lines.append(f"  WARNINGS ({len(warnings)}):")
            for issue in warnings:
                lines.append(f"    [{issue.code}] {issue.message}")

    out = _resolve_plan(output_path)
    format = _resolve_format(output_path, format)
    if format == "txt":
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    else:
        count_rows = [[k, str(v)] for k, v in sorted(layout.track_counts().items())]
        count_rows.append(["**TOTAL**", f"**{len(layout.tracks)}**"])
        layer_data = []
        for idx, ft in sorted(by_layer.items()):
            name = layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"
            layer_data.append({"layer": idx, "name": name, "feet": round(ft, 1),
                                "cars": int(ft * cpf), "turnouts": to_by_layer.get(idx, 0)})
        radii = layout.curve_radii()
        curve_data = {"count": len(radii), "min": round(min(radii), 1) if radii else None,
                      "max": round(max(radii), 1) if radii else None,
                      "mean": round(sum(radii) / len(radii), 1) if radii else None}
        od_data = (get_operation_density(path, layer_categories)["operations"]
                   if layer_categories else None)
        title = f"Layout Report: {layout.title1}"
        if format == "json":
            import json
            out.write_text(json.dumps({
                "title": layout.title1, "title2": layout.title2,
                "scale": scale, "version": layout.version,
                "room": {"width_ft": round(room_w, 1), "height_ft": round(room_h, 1),
                         "area_sqft": round(room_w * room_h, 0)},
                "date": str(datetime.date.today()),
                "track_counts": layout.track_counts(),
                "total_tracks": len(layout.tracks),
                "layers": layer_data,
                "total_ft": round(total_ft, 1),
                "total_cars": int(total_ft * cpf),
                "curves": curve_data,
                "operation_density": od_data,
                "validation_issues": [
                    {"severity": i.severity, "code": i.code,
                     "location_id": i.location_id, "message": i.message}
                    for i in validation_issues
                ],
            }, indent=2), encoding="utf-8")
        elif format == "md":
            layer_rows = [[str(d["layer"]), d["name"], f"{d['feet']:.1f}",
                           str(d["cars"]), str(d["turnouts"])] for d in layer_data]
            layer_rows.append(["—", "**TOTAL**", f"**{total_ft:.1f}**",
                                f"**{int(total_ft * cpf)}**",
                                f"**{sum(to_by_layer.values())}**"])
            md = [f"# {title}", ""]
            if layout.title2:
                md += [f"*{layout.title2}*", ""]
            md += [
                f"| Field | Value |", f"|---|---|",
                f"| Scale | {scale} |",
                f"| Room | {room_w:.1f}′ × {room_h:.1f}′ = {room_w * room_h:.0f} sq ft |",
                f"| Date | {datetime.date.today()} |",
                "", "## Track Counts by Type", "",
            ]
            md += _md_table(["Type", "Count"], count_rows)
            md += ["", "## Track Lengths by Layer", ""]
            md += _md_table(["Layer", "Name", "Feet", "Cars", "Turnouts"], layer_rows)
            md += ["", "## Curve Analysis", ""]
            if not radii:
                md.append("No curves found.")
            else:
                md += [f"- Curves: {curve_data['count']}",
                       f"- Min radius: {curve_data['min']}\"",
                       f"- Max radius: {curve_data['max']}\"",
                       f"- Mean radius: {curve_data['mean']}\""]
            if od_data:
                md += ["", "## Operation Density (Joe Fugate, MRH Oct 2014)", "",
                       f"| Metric | Value |", f"|---|---|",
                       f"| Max cars | **{od_data['max_cars']}** |",
                       f"| Cars moved / session | **{od_data['cars_moved_per_session']}** |",
                       f"| Max-to-main | **{od_data['max_to_main_pct']:.1f}%** → "
                       f"{od_data['max_to_main_label']} |"]
            md += ["", "## Validation Warnings", ""]
            if not validation_issues:
                md.append("No issues found.")
            else:
                for issue in validation_issues:
                    icon = "🔴" if issue.severity == "error" else "⚠️"
                    md.append(f"- {icon} **{issue.code}**: {issue.message}")
            out.write_text("\n".join(md) + "\n", encoding="utf-8")
        else:  # html
            ct_tbl = _html_table(["Type", "Count"], [[k, str(v)]
                                  for k, v in sorted(layout.track_counts().items())])
            ly_tbl = _html_table(
                ["Layer", "Name", "Feet", "Cars", "Turnouts"],
                [[str(d["layer"]), d["name"], f"{d['feet']:.1f}",
                  str(d["cars"]), str(d["turnouts"])] for d in layer_data],
            )
            curve_html = "<p>No curves found.</p>" if not radii else (
                f"<p>Curves: {curve_data['count']} &nbsp;|&nbsp; "
                f"Min: {curve_data['min']}\" &nbsp;|&nbsp; "
                f"Max: {curve_data['max']}\" &nbsp;|&nbsp; "
                f"Mean: {curve_data['mean']}\"</p>"
            )
            body = (
                f"<h1>{title}</h1>"
                + (f"<p><em>{layout.title2}</em></p>" if layout.title2 else "")
                + f"<div class='summary'>"
                f"<p><strong>Scale:</strong> {scale} &nbsp;|&nbsp; "
                f"<strong>Room:</strong> {room_w:.1f}′ × {room_h:.1f}′ = "
                f"{room_w * room_h:.0f} sq ft &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p></div>"
                f"<h2>Track Counts</h2>{ct_tbl}"
                f"<h2>Track Lengths by Layer</h2>{ly_tbl}"
                f"<h2>Curve Analysis</h2>{curve_html}"
            )
            if od_data:
                od_tbl = _html_table(
                    ["Metric", "Value"],
                    [["Max cars", f"<strong>{od_data['max_cars']}</strong>"],
                     ["Cars moved / session",
                      f"<strong>{od_data['cars_moved_per_session']}</strong>"],
                     ["Max-to-main",
                      f"<strong>{od_data['max_to_main_pct']:.1f}%</strong> → "
                      f"{od_data['max_to_main_label']}"]],
                )
                body += f"<h2>Operation Density</h2>{od_tbl}"
            if not validation_issues:
                val_html = "<p>No issues found.</p>"
            else:
                rows = []
                for issue in validation_issues:
                    sev = "error" if issue.severity == "error" else "warning"
                    rows.append(f"<tr class='{sev}'>"
                                f"<td>{issue.severity}</td>"
                                f"<td>{issue.code}</td>"
                                f"<td>{issue.message}</td></tr>")
                val_html = ("<table><thead><tr><th>Severity</th><th>Code</th>"
                            "<th>Message</th></tr></thead><tbody>"
                            + "".join(rows) + "</tbody></table>")
            body += f"<h2>Validation Warnings</h2>{val_html}"
            out.write_text(_html_page(title, body), encoding="utf-8")
    return f"Report written to {out}"


@mcp.tool()
def write_equipment_report(
    path: str,
    output_path: str,
    format: str = "txt",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write an equipment suitability report based on the layout's minimum curve radius.

    Compares the minimum curve radius against published minimums for common
    equipment classes. Shows PASS / MARGINAL (within 2\" of minimum) / FAIL.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the report.
        format: Output format — "txt" (default), "md", "html", or "json".
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    layout = _load_layout(path, layers, groups)
    scale = layout.scale
    radii = [r for r in layout.curve_radii() if r >= 9.0]  # skip decorative curves
    min_r = min(radii) if radii else None

    ho_ratio = SCALE_RATIOS.get("HO", 87.1)
    sr = SCALE_RATIOS.get(scale, 87.1)
    sf = ho_ratio / sr

    lines: list[str] = [
        "EQUIPMENT SUITABILITY REPORT",
        f"  Layout : {layout.title1}",
        f"  Scale  : {scale}",
        f"  Date   : {datetime.date.today()}",
    ]
    if min_r is None:
        lines.append("  No usable curves found — cannot assess equipment suitability.")
    else:
        lines += [
            f"  Min curve radius: {min_r:.1f}\" model  "
            f"(curves < 9\" excluded as likely decorative)",
            "",
            "EQUIPMENT COMPATIBILITY",
            f"  {'Equipment Class':44s}  {'Min Radius':>10s}  {'Status':>10s}",
            f"  {'-'*44}  {'-'*10}  {'-'*10}",
        ]
        for name, ho_thresh in _EQUIPMENT_THRESHOLDS:
            thresh = ho_thresh * sf
            if min_r >= thresh:
                status = "PASS"
            elif min_r >= thresh - 2.0 * sf:
                status = "MARGINAL"
            else:
                status = "FAIL"
            lines.append(
                f"  {name:44s}  {thresh:>8.1f}\"  {status:>10s}"
            )
        lines += [
            "",
            f"Thresholds scaled from HO reference (factor {sf:.3f} for {scale}).",
            "MARGINAL = within 2\" (scaled) of minimum; test with your specific models.",
        ]

    out = _resolve_plan(output_path)
    format = _resolve_format(output_path, format)
    if format == "txt":
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    else:
        # Build equipment rows for structured formats
        if min_r is None:
            eq_rows = []
        else:
            eq_rows = []
            for name, ho_thresh in _EQUIPMENT_THRESHOLDS:
                thresh = ho_thresh * sf
                if min_r >= thresh:
                    status = "PASS"
                elif min_r >= thresh - 2.0 * sf:
                    status = "MARGINAL"
                else:
                    status = "FAIL"
                eq_rows.append({"name": name, "min_radius_in": round(thresh, 1),
                                 "status": status})
        title = f"Equipment Suitability Report: {layout.title1}"
        if format == "json":
            import json
            out.write_text(json.dumps({
                "title": layout.title1, "scale": scale,
                "date": str(datetime.date.today()),
                "min_curve_radius_in": min_r,
                "equipment": eq_rows,
                "note": f"Thresholds scaled from HO (factor {sf:.3f} for {scale}). "
                        "MARGINAL = within 2\" scaled of minimum.",
            }, indent=2), encoding="utf-8")
        elif format == "md":
            md = [f"# {title}", "",
                  f"**Scale:** {scale}  |  **Date:** {datetime.date.today()}"]
            if min_r is None:
                md += ["", "No usable curves found."]
            else:
                md += ["", f"**Minimum curve radius:** {min_r:.1f}\"  "
                           "(curves < 9\" excluded as decorative)", ""]
                md += _md_table(
                    ["Equipment Class", "Min Radius", "Status"],
                    [[r["name"], f"{r['min_radius_in']:.1f}\"", r["status"]]
                     for r in eq_rows],
                )
                md += ["", f"*Thresholds scaled from HO (factor {sf:.3f} for {scale}). "
                           "MARGINAL = within 2\" scaled of minimum; test with your models.*"]
            out.write_text("\n".join(md) + "\n", encoding="utf-8")
        else:  # html
            def _row_cls(row):
                return row[2].lower()
            if min_r is None:
                tbl_html = "<p>No usable curves found.</p>"
            else:
                tbl_html = _html_table(
                    ["Equipment Class", "Min Radius", "Status"],
                    [[r["name"], f"{r['min_radius_in']:.1f}\"", r["status"]]
                     for r in eq_rows],
                    row_class_fn=lambda r: r[2].lower(),
                )
            body = (
                f"<h1>{title}</h1>"
                f"<p><strong>Scale:</strong> {scale} &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p>"
            )
            if min_r is not None:
                body += (
                    f"<p><strong>Minimum curve radius:</strong> {min_r:.1f}\" "
                    f"(curves &lt; 9\" excluded as decorative)</p>"
                    f"<h2>Equipment Compatibility</h2>{tbl_html}"
                    f"<p><em>Thresholds scaled from HO (factor {sf:.3f} for {scale}). "
                    f"MARGINAL = within 2\" scaled of minimum; test with your specific models.</em></p>"
                )
            out.write_text(_html_page(title, body), encoding="utf-8")
    return f"Report written to {out}"


@mcp.tool()
def write_turnout_report(
    path: str,
    output_path: str,
    format: str = "txt",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write a turnout density report to a text file.

    Reports total turnouts, density (turnouts per 100 ft of track), and a
    per-layer breakdown. Flags layers with density > 10/100 ft as switching-heavy.
    Also lists any turnout objects with fewer than 3 endpoints.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the .txt report.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    layout = _load_layout(path, layers, groups)
    total_ft = layout.total_length_real_feet()
    total_turnouts = sum(1 for t in layout.tracks if t.kind == "TURNOUT")
    by_layer = layout.length_by_layer()
    to_by_layer = layout.turnouts_by_layer()

    global_density = (total_turnouts / total_ft * 100.0) if total_ft > 0 else 0.0

    lines: list[str] = [
        "TURNOUT DENSITY REPORT",
        f"  Layout  : {layout.title1}",
        f"  Scale   : {layout.scale}",
        f"  Date    : {datetime.date.today()}",
        "",
        "OVERALL",
        f"  Total turnouts: {total_turnouts}",
        f"  Total track   : {total_ft:.1f} ft",
        f"  Density       : {global_density:.1f} per 100 ft",
        "",
        "BY LAYER",
        f"  {'Lyr':>3s}  {'Name':16s}  {'Feet':>8s}  {'T/O':>5s}  {'Density/100ft':>14s}  {'Flag':4s}",
        f"  {'---':>3s}  {'-'*16}  {'-'*8}  {'-'*5}  {'-'*14}  {'-'*4}",
    ]
    for idx, ft in sorted(by_layer.items()):
        name = layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"
        turnouts = to_by_layer.get(idx, 0)
        density = (turnouts / ft * 100.0) if ft > 0 else 0.0
        flag = "***" if density > 10.0 else ""
        lines.append(
            f"  {idx:>3d}  {name:16s}  {ft:8.1f}  {turnouts:5d}"
            f"  {density:14.1f}  {flag}"
        )

    # Turnouts with < 3 endpoints
    partial = [t for t in layout.tracks if t.kind == "TURNOUT" and len(t.endpoints) < 3]
    lines += ["", "PARTIAL TURNOUTS (fewer than 3 endpoints — may be broken/incomplete)"]
    if partial:
        for t in partial:
            lines.append(f"  ID {t.id}: {len(t.endpoints)} endpoint(s), layer {t.layer}")
    else:
        lines.append("  None found.")

    has_heavy = any(
        (to_by_layer.get(idx, 0) / ft * 100.0) > 10.0
        for idx, ft in by_layer.items() if ft > 0
    )
    if has_heavy:
        lines += ["", "*** Layers with density > 10/100 ft are switching-heavy (possible staging yard)."]

    out = _resolve_plan(output_path)
    format = _resolve_format(output_path, format)
    if format == "txt":
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    else:
        layer_rows = []
        for idx, ft in sorted(by_layer.items()):
            name = layout.layers[idx].name if idx in layout.layers else f"Layer {idx}"
            turnouts = to_by_layer.get(idx, 0)
            density = (turnouts / ft * 100.0) if ft > 0 else 0.0
            flag = "⚠" if density > 10.0 else ""
            layer_rows.append([str(idx), name, f"{ft:.1f}", str(turnouts),
                                f"{density:.1f}", flag])
        partial_rows = [{"id": t.id, "endpoints": len(t.endpoints), "layer": t.layer}
                        for t in layout.tracks if t.kind == "TURNOUT" and len(t.endpoints) < 3]
        title = f"Turnout Report: {layout.title1}"
        if format == "json":
            import json
            out.write_text(json.dumps({
                "title": layout.title1, "scale": layout.scale,
                "date": str(datetime.date.today()),
                "total_turnouts": total_turnouts,
                "total_track_ft": round(total_ft, 1),
                "global_density_per_100ft": round(global_density, 1),
                "by_layer": [{"layer": int(r[0]), "name": r[1], "feet": float(r[2]),
                               "turnouts": int(r[3]), "density_per_100ft": float(r[4])}
                              for r in layer_rows],
                "partial_turnouts": partial_rows,
            }, indent=2), encoding="utf-8")
        elif format == "md":
            md = [f"# {title}", "",
                  f"**Scale:** {layout.scale}  |  **Date:** {datetime.date.today()}", "",
                  "## Overall", "",
                  f"- Total turnouts: **{total_turnouts}**",
                  f"- Total track: **{total_ft:.1f} ft**",
                  f"- Density: **{global_density:.1f}** per 100 ft", "",
                  "## By Layer", ""]
            md += _md_table(["Layer", "Name", "Feet", "Turnouts", "Density/100ft", ""],
                             layer_rows)
            md += ["", "## Partial Turnouts (fewer than 3 endpoints)", ""]
            if partial_rows:
                for p in partial_rows:
                    md.append(f"- Track ID {p['id']}: {p['endpoints']} endpoint(s), layer {p['layer']}")
            else:
                md.append("None found.")
            out.write_text("\n".join(md) + "\n", encoding="utf-8")
        else:  # html
            tbl = _html_table(["Layer", "Name", "Feet", "Turnouts", "Density/100ft", "Flag"],
                               layer_rows)
            body = (
                f"<h1>{title}</h1>"
                f"<p><strong>Scale:</strong> {layout.scale} &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p>"
                f"<div class='summary'>"
                f"<p><strong>Total turnouts:</strong> {total_turnouts}</p>"
                f"<p><strong>Total track:</strong> {total_ft:.1f} ft</p>"
                f"<p><strong>Density:</strong> {global_density:.1f} per 100 ft</p></div>"
                f"<h2>By Layer</h2>{tbl}"
            )
            if partial_rows:
                items = "".join(f"<li>Track ID {p['id']}: {p['endpoints']} endpoint(s), "
                                f"layer {p['layer']}</li>" for p in partial_rows)
                body += f"<h2>Partial Turnouts</h2><ul>{items}</ul>"
            out.write_text(_html_page(title, body), encoding="utf-8")
    return f"Report written to {out}"


@mcp.tool()
def write_gaps_report(
    path: str,
    output_path: str,
    format: str = "txt",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write an open endpoints (track gaps) report.

    Lists every unconnected endpoint with its track ID, position, and angle.
    Groups pairs of endpoints within 0.1 model inches of each other as
    near misses (should likely be connected).

    Turntable stall endpoints are intentionally open and are reported
    separately — they do not appear in the gap analysis. That includes a
    sectional turntable drawn as a turnout (more than 4 ends, all pointing
    out from one centre), whose unused positions are open ends.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the report.
        format: Output format — "txt" (default), "md", "html", or "json".
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    layout = _load_layout(path, layers, groups)
    all_open = [
        {"track_id": tid, "x": ep.x, "y": ep.y, "angle": ep.angle}
        for tid, ep in layout.unconnected_endpoints()
    ]

    turntable_ids = turntable_like_ids(layout)
    open_eps = [ep for ep in all_open if ep["track_id"] not in turntable_ids]
    tt_stalls = [ep for ep in all_open if ep["track_id"] in turntable_ids]

    pairs = _near_miss_pairs(open_eps)
    near_miss_indices: set[int] = set()
    for i, j in pairs:
        near_miss_indices.add(i)
        near_miss_indices.add(j)
    isolated = [i for i in range(len(open_eps)) if i not in near_miss_indices]

    tt_ids_str = (
        ", ".join(str(i) for i in sorted({ep["track_id"] for ep in tt_stalls}))
        if tt_stalls else "none"
    )

    lines: list[str] = [
        "TRACK GAPS REPORT",
        f"  Layout : {layout.title1}",
        f"  Scale  : {layout.scale}",
        f"  Date   : {datetime.date.today()}",
        "",
        "SUMMARY",
        f"  Turntable stalls (open by design) : {len(tt_stalls):4d}  (track IDs: {tt_ids_str})",
        f"  Track gaps to check               : {len(open_eps):4d}",
        f"  Near-miss pairs                   : {len(pairs):4d}  (endpoints within 0.1\" — should connect)",
        f"  Isolated open ends                : {len(isolated):4d}",
    ]

    if pairs:
        lines += ["", "NEAR-MISS PAIRS (should likely be connected)"]
        for i, j in pairs:
            a, b = open_eps[i], open_eps[j]
            dist = math.hypot(b["x"] - a["x"], b["y"] - a["y"])
            lines.append(
                f"  Track {a['track_id']:4d}  ({a['x']:8.3f}, {a['y']:8.3f})"
                f"  ↔  Track {b['track_id']:4d}  ({b['x']:8.3f}, {b['y']:8.3f})"
                f"  gap={dist:.4f}\""
            )

    if open_eps:
        lines += ["", "ALL OPEN TRACK ENDPOINTS"]
        lines.append(
            f"  {'Track':>5s}  {'X':>10s}  {'Y':>10s}  {'Angle':>8s}  {'Note':5s}"
        )
        lines.append(
            f"  {'-----':>5s}  {'-'*10}  {'-'*10}  {'-'*8}  {'-'*10}"
        )
        for i, ep in enumerate(open_eps):
            note = "near-miss" if i in near_miss_indices else ""
            lines.append(
                f"  {ep['track_id']:>5d}  {ep['x']:10.3f}  {ep['y']:10.3f}"
                f"  {ep['angle']:8.2f}  {note}"
            )

    out = _resolve_plan(output_path)
    format = _resolve_format(output_path, format)
    if format == "txt":
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    else:
        title = f"Track Gaps Report: {layout.title1}"
        nm_list = [{"track_a": open_eps[i]["track_id"],
                    "track_b": open_eps[j]["track_id"],
                    "x_a": round(open_eps[i]["x"], 3),
                    "y_a": round(open_eps[i]["y"], 3),
                    "x_b": round(open_eps[j]["x"], 3),
                    "y_b": round(open_eps[j]["y"], 3),
                    "gap_in": round(math.hypot(open_eps[j]["x"] - open_eps[i]["x"],
                                               open_eps[j]["y"] - open_eps[i]["y"]), 4)}
                   for i, j in pairs]
        ep_list = [{"track_id": ep["track_id"], "x": round(ep["x"], 3),
                    "y": round(ep["y"], 3), "angle": round(ep["angle"], 2),
                    "near_miss": i in near_miss_indices}
                   for i, ep in enumerate(open_eps)]
        if format == "json":
            import json
            out.write_text(json.dumps({
                "title": layout.title1, "scale": layout.scale,
                "date": str(datetime.date.today()),
                "turntable_stalls": len(tt_stalls),
                "open_endpoints": len(open_eps),
                "near_miss_pairs": len(pairs),
                "isolated_open_ends": len(isolated),
                "near_misses": nm_list,
                "endpoints": ep_list,
            }, indent=2), encoding="utf-8")
        elif format == "md":
            md = [f"# {title}", "",
                  f"**Scale:** {layout.scale}  |  **Date:** {datetime.date.today()}", "",
                  "## Summary", "",
                  f"| Item | Count |", f"|---|---|",
                  f"| Turntable stalls (open by design) | {len(tt_stalls)} |",
                  f"| Track gaps to check | **{len(open_eps)}** |",
                  f"| Near-miss pairs (should connect) | {len(pairs)} |",
                  f"| Isolated open ends | {len(isolated)} |"]
            if nm_list:
                md += ["", "## Near-Miss Pairs", ""]
                md += _md_table(
                    ["Track A", "Track B", "Gap (\")"],
                    [[str(r["track_a"]), str(r["track_b"]), f"{r['gap_in']:.4f}"]
                     for r in nm_list],
                )
            if ep_list:
                md += ["", "## All Open Endpoints", ""]
                md += _md_table(
                    ["Track", "X", "Y", "Angle", "Note"],
                    [[str(r["track_id"]), f"{r['x']:.3f}", f"{r['y']:.3f}",
                      f"{r['angle']:.2f}", "near-miss" if r["near_miss"] else ""]
                     for r in ep_list],
                )
            out.write_text("\n".join(md) + "\n", encoding="utf-8")
        else:  # html
            summary_tbl = _html_table(
                ["Item", "Count"],
                [["Turntable stalls (open by design)", str(len(tt_stalls))],
                 ["Track gaps to check", f"<strong>{len(open_eps)}</strong>"],
                 ["Near-miss pairs (should connect)", str(len(pairs))],
                 ["Isolated open ends", str(len(isolated))]],
            )
            body = (
                f"<h1>{title}</h1>"
                f"<p><strong>Scale:</strong> {layout.scale} &nbsp;|&nbsp; "
                f"<strong>Date:</strong> {datetime.date.today()}</p>"
                f"<h2>Summary</h2>{summary_tbl}"
            )
            if nm_list:
                nm_tbl = _html_table(
                    ["Track A", "Track B", "Gap (\")"],
                    [[str(r["track_a"]), str(r["track_b"]), f"{r['gap_in']:.4f}"]
                     for r in nm_list],
                )
                body += f"<h2>Near-Miss Pairs</h2>{nm_tbl}"
            if ep_list:
                ep_tbl = _html_table(
                    ["Track", "X", "Y", "Angle", "Note"],
                    [[str(r["track_id"]), f"{r['x']:.3f}", f"{r['y']:.3f}",
                      f"{r['angle']:.2f}", "near-miss" if r["near_miss"] else ""]
                     for r in ep_list],
                )
                body += f"<h2>All Open Endpoints</h2>{ep_tbl}"
            out.write_text(_html_page(title, body), encoding="utf-8")
    return f"Report written to {out}"


# ---------------------------------------------------------------------------
# SVG radius map
# ---------------------------------------------------------------------------


_arc_polyline = arc_polyline


@mcp.tool()
def write_radius_map(
    path: str,
    output_path: str,
    flag_radius: float | None = None,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Generate an SVG map of the layout with curves color-coded by radius.

    Useful for visually identifying curves that may be too tight for
    reliable equipment operation.

    Color coding (model inches, scaled to layout's gauge):
      Red    — below flag_radius (default 18\" HO-equivalent): likely problematic
      Orange — flag_radius to 1.5×: tight but operable for most stock
      Yellow — 1.5× to 2×flag_radius: marginal for long cars/steam
      Gray   — above 2×flag_radius: normal

    Problem curves (below 2×flag_radius) are labeled with track ID and radius.

    Args:
        path: Path to the source .xtc or .xtce file.
        output_path: Destination path for the .svg file.
        flag_radius: Model-inch threshold for red flagging. Defaults to
            18\" HO scaled to the layout's scale.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns:
        Confirmation message with the absolute path written.
    """
    layout = _load_layout(path, layers, groups)
    scale = layout.scale

    ho_ratio = SCALE_RATIOS.get("HO", 87.1)
    sr = SCALE_RATIOS.get(scale, 87.1)
    if flag_radius is None:
        flag_radius = 18.0 * ho_ratio / sr

    thresh_orange = flag_radius * 1.5
    thresh_yellow = flag_radius * 2.0

    def curve_class(r: float) -> str:
        if r < flag_radius:
            return "curve-red"
        if r < thresh_orange:
            return "curve-orange"
        if r < thresh_yellow:
            return "curve-yellow"
        return "curve-normal"

    room_w = layout.room_width or 200.0
    room_h = layout.room_height or 200.0
    px_scale = 1200.0 / max(room_w, room_h)
    svg_w = int(room_w * px_scale)
    svg_h = int(room_h * px_scale)

    def tx(x: float) -> str:
        return f"{x * px_scale:.1f}"

    def ty(y: float) -> str:
        return f"{(room_h - y) * px_scale:.1f}"

    def txf(x: float) -> float:
        return x * px_scale

    def tyf(y: float) -> float:
        return (room_h - y) * px_scale

    elements: list[str] = []

    for t in layout.tracks:
        eps = t.endpoints
        if len(eps) < 2:
            continue

        if t.kind in {"STRAIGHT", "JOINT"}:
            elements.append(
                f'<line x1="{tx(eps[0].x)}" y1="{ty(eps[0].y)}"'
                f' x2="{tx(eps[1].x)}" y2="{ty(eps[1].y)}" class="straight"/>'
            )

        elif t.kind == "CURVE":
            cx_ = t.extra.get("cx")
            cy_ = t.extra.get("cy")
            r = t.extra.get("radius", 0.0)
            if cx_ is None or r <= 0:
                continue
            arc_deg = ((eps[1].angle - eps[0].angle + 180.0) % 360.0 + 360.0) % 360.0
            pts = _arc_polyline(cx_, cy_, r, eps[0].x, eps[0].y, eps[1].x, eps[1].y, arc_deg)
            # Y-flip each sampled point
            svg_pts = " ".join(f"{txf(px):.1f},{tyf(py):.1f}" for px, py in pts)
            cls = curve_class(r)
            elements.append(f'<polyline points="{svg_pts}" class="{cls}"/>')
            if r < thresh_yellow:
                mid = pts[len(pts) // 2]
                elements.append(
                    f'<text x="{txf(mid[0]):.1f}" y="{tyf(mid[1]):.1f}"'
                    f' class="label">{t.id}: {r:.1f}"</text>'
                )

        elif t.kind == "TURNOUT":
            x1s, y1s = tx(eps[0].x), ty(eps[0].y)
            x2s, y2s = tx(eps[1].x), ty(eps[1].y)
            elements.append(
                f'<line x1="{x1s}" y1="{y1s}" x2="{x2s}" y2="{y2s}" class="turnout"/>'
            )
            if len(eps) >= 3:
                elements.append(
                    f'<line x1="{x1s}" y1="{y1s}"'
                    f' x2="{tx(eps[2].x)}" y2="{ty(eps[2].y)}" class="turnout"/>'
                )

        elif t.kind == "TURNTABLE":
            cx_ = t.extra.get("cx")
            cy_ = t.extra.get("cy")
            r = t.extra.get("radius", 0.0)
            if cx_ is None or r <= 0:
                continue
            elements.append(
                f'<circle cx="{tx(cx_)}" cy="{ty(cy_)}" r="{r * px_scale:.1f}"'
                f' class="turntable"/>'
            )

        else:
            # CORNU, BEZIER, etc. — draw as straight line between first two endpoints
            elements.append(
                f'<line x1="{tx(eps[0].x)}" y1="{ty(eps[0].y)}"'
                f' x2="{tx(eps[1].x)}" y2="{ty(eps[1].y)}" class="straight"/>'
            )

    # Legend
    leg_x, leg_y = 10, svg_h - 80
    legend = [
        f'<rect x="{leg_x}" y="{leg_y}" width="16" height="6" fill="#cc0000"/>',
        f'<text x="{leg_x + 22}" y="{leg_y + 7}" class="legend">Radius &lt; {flag_radius:.1f}" (problem)</text>',
        f'<rect x="{leg_x}" y="{leg_y + 14}" width="16" height="6" fill="#ff8800"/>',
        f'<text x="{leg_x + 22}" y="{leg_y + 21}" class="legend">Radius {flag_radius:.1f}–{thresh_orange:.1f}" (tight)</text>',
        f'<rect x="{leg_x}" y="{leg_y + 28}" width="16" height="6" fill="#ccaa00"/>',
        f'<text x="{leg_x + 22}" y="{leg_y + 35}" class="legend">Radius {thresh_orange:.1f}–{thresh_yellow:.1f}" (marginal)</text>',
        f'<rect x="{leg_x}" y="{leg_y + 42}" width="16" height="6" fill="#888"/>',
        f'<text x="{leg_x + 22}" y="{leg_y + 49}" class="legend">Normal (≥ {thresh_yellow:.1f}")</text>',
    ]

    css = """\
<style>
  .straight     { stroke: #444; stroke-width: 2; fill: none; }
  .curve-normal { stroke: #888; stroke-width: 2; fill: none; }
  .curve-yellow { stroke: #ccaa00; stroke-width: 3; fill: none; }
  .curve-orange { stroke: #ff8800; stroke-width: 3; fill: none; }
  .curve-red    { stroke: #cc0000; stroke-width: 3; fill: none; }
  .turnout      { stroke: #444; stroke-width: 2; fill: none; }
  .turntable    { stroke: #666; stroke-width: 2; fill: #ddd; fill-opacity: 0.5; }
  .label        { font-size: 10px; fill: #000; font-family: monospace; }
  .legend       { font-size: 11px; fill: #333; font-family: sans-serif; }
</style>"""

    title = layout.title1 or "Layout"
    svg_lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{svg_w}" height="{svg_h}"'
        f' viewBox="0 0 {svg_w} {svg_h}">',
        css,
        f'<rect width="{svg_w}" height="{svg_h}" fill="white"/>',
        f'<rect x="0" y="0" width="{svg_w}" height="{svg_h}" fill="none" stroke="#ccc" stroke-width="1"/>',
        f'<text x="{svg_w // 2}" y="16" text-anchor="middle" font-size="14"'
        f' font-family="sans-serif">{title} — Curve Radius Map</text>',
    ] + elements + legend + ["</svg>"]

    out = _resolve_plan(output_path)
    out.write_text("\n".join(svg_lines) + "\n", encoding="utf-8")
    return f"SVG radius map written to {out}"


# ---------------------------------------------------------------------------
# Tools — write operations
# ---------------------------------------------------------------------------


def _delete_track_block(lines: list[str], track_id: int) -> list[str]:
    """Return lines with the block for track_id removed.

    Raises ValueError if track_id is not found.
    """
    start = None
    for i, line in enumerate(lines):
        parts = line.split()
        if parts and parts[0] in TRACK_KINDS:
            try:
                if int(parts[1]) == track_id:
                    start = i
                    break
            except (ValueError, IndexError):
                pass
    if start is None:
        raise ValueError(f"Track ID {track_id} not found in layout")
    end = start + 1
    while end < len(lines) and lines[end].startswith("\t"):
        end += 1
    return lines[:start] + lines[end:]


@mcp.tool()
def delete_track(path: str, track_id: int) -> str:
    """Delete a track object from a layout file by its numeric ID.

    Use this to remove drawing errors or phantom tracks that should not
    exist. The layout is copied to <name>_vN.xtc first, then rewritten.
    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (absolute or relative to XTRKCAD_PLANS_DIR).
        track_id: Numeric track ID to remove (visible in XTrkCAD Properties dialog).
    """
    p = _resolve_plan(path)
    lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    from xtrkcad_mcp.generator import _version_backup

    updated = _delete_track_block(lines, track_id)
    backup = _version_backup(p)
    p.write_text("\n".join(updated) + "\n", encoding="utf-8")
    return f"Track {track_id} deleted from {p} (backup: {backup}). {CLOSE_IN_XTRKCAD}"


@mcp.tool()
def find_dead_connections(path: str) -> list[dict]:
    """Find T (connected) endpoint records that reference a nonexistent track ID.

    These arise when a track is deleted while other tracks still hold T records
    pointing to it. Returns one entry per dangling endpoint.

    Args:
        path: Path to the .xtc layout file (absolute or relative to XTRKCAD_PLANS_DIR).
    """
    p = _resolve_plan(path)
    layout = parse_file(p)
    valid_ids = {t.id for t in layout.tracks}
    dead = []
    for track in layout.tracks:
        for ep in track.endpoints:
            if ep.connected_to is not None and ep.connected_to not in valid_ids:
                dead.append({
                    "track_id": track.id,
                    "dead_reference": ep.connected_to,
                    "x": ep.x,
                    "y": ep.y,
                    "angle": ep.angle,
                })
    return dead


def _fix_dead_t_lines(lines: list[str], dead_ids: set[int]) -> tuple[list[str], int]:
    """Replace T sub-records referencing dead_ids with E (open endpoint) records."""
    result = []
    count = 0
    for line in lines:
        if line.startswith("\t"):
            parts = line.strip().split()
            # T id x y angle (old files) or T4 id x y angle ... (version 13+):
            # the open end is E / E4 with the same fields, less the id.
            if parts and parts[0] in ("T", "T4") and len(parts) >= 5:
                try:
                    if int(parts[1]) in dead_ids:
                        kind = "E" if parts[0] == "T" else "E4"
                        result.append("\t" + " ".join([kind] + parts[2:]))
                        count += 1
                        continue
                except (ValueError, IndexError):
                    pass
        result.append(line)
    return result, count


@mcp.tool()
def fix_dead_connections(path: str) -> str:
    """Convert dangling T endpoint records to open E endpoints in place.

    After deleting a track, any track that was connected to it retains a T
    record pointing to the now-missing ID. This tool finds those records and
    rewrites them as open E endpoints so the gaps show up correctly. The
    layout is copied to <name>_vN.xtc first.
    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (absolute or relative to XTRKCAD_PLANS_DIR).
    """
    p = _resolve_plan(path)
    layout = parse_file(p)
    valid_ids = {t.id for t in layout.tracks}
    dead_ids: set[int] = set()
    for track in layout.tracks:
        for ep in track.endpoints:
            if ep.connected_to is not None and ep.connected_to not in valid_ids:
                dead_ids.add(ep.connected_to)
    if not dead_ids:
        return "No dead connections found"
    lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    from xtrkcad_mcp.generator import _version_backup

    updated, count = _fix_dead_t_lines(lines, dead_ids)
    backup = _version_backup(p)
    p.write_text("\n".join(updated) + "\n", encoding="utf-8")
    return (f"Fixed {count} dead endpoint(s) referencing deleted track ID(s): "
            f"{sorted(dead_ids)} (backup: {backup}). {CLOSE_IN_XTRKCAD}")


# ---------------------------------------------------------------------------
# Station distance tools
# ---------------------------------------------------------------------------


@mcp.tool()
def get_stations(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """List the layout's stations.

    A layout with Operating Data Conventions notes (a railroad note and
    station notes with MPs) lists one entry per station note: its id
    ("name"), "station_name", where the note is, and the station's MP from
    the milepost model, as the export has it ("source": "conventions").
    Otherwise stations are text NOTEs beginning 'STATION:' (the older
    annotations), each snapped to its nearest track endpoint
    ("source": "text notes").

    Args:
        path: Path to the .xtc layout file (absolute or relative to XTRKCAD_PLANS_DIR).
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.
    """
    p = _resolve_plan(path)
    layout = _load_layout(path, layers, groups)
    from xtrkcad_mcp.conventions import read_convention_notes
    notes, _ = read_convention_notes(layout)
    station_notes = [n for n in notes if n.kind == "station"]
    export = (build_export_v2(layout, issues=[])
              if station_notes and any(n.kind == "railroad" for n in notes) else None)
    if export and any(st["mp"] is not None for st in export["stations"]):
        by_key = {(st["id"], st["railroad"], st["subdivision"]): st for st in export["stations"]}
        out = []
        for n in station_notes:
            st = by_key.get((n.id, n.railroad, n.subdivision)) or next(
                (x for x in export["stations"] if x["id"] == n.id), {})
            out.append({
                "name": n.id, "station_name": n.fields.get("name") or st.get("name"),
                "note_id": n.note_id, "x": round(n.x, 4), "y": round(n.y, 4),
                "mp": st.get("mp"), "railroad": st.get("railroad"),
                "subdivision": st.get("subdivision"), "terminus": st.get("terminus"),
                "source": "conventions",
            })
        return out
    stations = extract_stations(layout)
    return [
        {
            "source": "text notes",
            "name": s.name,
            "note_id": s.note_id,
            "x": round(s.x, 4),
            "y": round(s.y, 4),
            "nearest_track_id": s.nearest_ep[0],
            "nearest_ep_idx": s.nearest_ep[1],
            "snap_distance_in": round(s.snap_dist, 4),
        }
        for s in stations
    ]


@mcp.tool()
def get_station_distances(
    path: str,
    layer_categories: dict | None = None,
    route_layer_names: list[str] | None = None,
    exclude_turnouts: bool = False,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """Distances between the layout's stations.

    A layout with Operating Data Conventions notes (a railroad note and
    stations with MPs) gets the distance along the main between each pair's
    MPs, per subdivision: the same figures as write_station_distance_report
    and the export's segments ("source": "mileposts", with "mp_distance").
    The layer and turnout options below don't apply to it.

    Otherwise (STATION: text notes, the older annotations) distances are the
    shortest path along connected track between the notes' nearest tracks,
    weighted by track length ("source": "track path"). Results are in model
    inches and prototype feet either way.

    Layer filtering (optional):
      Provide layer_categories (e.g. {"0": "mainline", "1": "connecting"}) and
      route_layer_names (e.g. ["mainline", "connecting"]) to restrict the path
      to specific track categories.  Useful for mainline-only routing.

    Turnout handling:
      Set exclude_turnouts=True to treat TURNOUT lengths as zero — the switch
      acts as a free connection rather than adding distance.  Use this when
      measuring siding/storage capacity so the switch throat is not counted.

    Args:
        path: Path to the .xtc layout file.
        layer_categories: Optional map of layer index → category name.
        route_layer_names: Optional list of category names to restrict routing.
        exclude_turnouts: If True, TURNOUT track lengths are excluded from totals.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.
    """
    p = _resolve_plan(path)
    layout = _load_layout(path, layers, groups)
    v2 = _sd.station_distances_v2(layout)
    if v2 is not None:
        return [
            {"from": pr["from"], "to": pr["to"],
             "distance_model_in": pr["distance_model_in"],
             "distance_proto_ft": pr["distance_proto_ft"],
             "reachable": True, "mp_distance": pr["mp_distance"],
             "railroad": sub["railroad"], "subdivision": sub["subdivision"],
             "source": "mileposts"}
            for sub in v2["subdivisions"] for pr in sub["pairs"]
        ]
    results = compute_distances(
        layout,
        layer_categories=layer_categories,
        route_layer_names=route_layer_names,
        exclude_turnouts=exclude_turnouts,
    )
    return [
        {
            "from": r.from_station,
            "to": r.to_station,
            "distance_model_in": round(r.distance_model_in, 2),
            "distance_proto_ft": round(r.distance_proto_ft, 1),
            "reachable": r.reachable,
            "source": "track path",
        }
        for r in results
    ]


@mcp.tool()
def write_station_distance_report(
    path: str,
    output_path: str,
    layer_categories: dict | None = None,
    route_layer_names: list[str] | None = None,
    exclude_turnouts: bool = False,
    format: str = "md",
    stations_yaml: str = "",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> str:
    """Write a station distance report to a file.

    With convention notes (a railroad note and stations with MPs, Operating
    Data Conventions v1), the report is built from the milepost model: one
    table per railroad and subdivision, stations in MP order, and every
    pair's distance as the MP difference times that subdivision's own
    mp_scale (the main-track distance). A joint station is listed once on
    each subdivision. route_layer_names, exclude_turnouts and stations_yaml
    don't apply there; the report says so when they are given.

    Otherwise (STATION: text notes, no MP anchors) it reports the shortest
    track-graph distance between every pair of STATION:
    notes in model inches and mileposts.  Milepost scale is read from a
    stations.yaml file (mp_scale field, layout inches per MP); defaults to
    12 (1 MP = 12 layout inches) when no stations.yaml is provided.

    Terminus stations whose STATION: note sits on an isolated yard stub are
    automatically re-anchored via their @ref_tag to the corresponding
    REFERENCE: note on the connected mainline (e.g. WP @MP_ZERO → REFERENCE:
    MP_ZERO placed at the WP yard throat switch).

    Supports layer filtering and turnout exclusion — see get_station_distances
    for parameter details.

    Args:
        path: Path to the .xtc layout file.
        output_path: Where to write the report (.md or .json).
        layer_categories: Optional map of layer index → category name.
        route_layer_names: Optional list of category names to restrict routing.
        exclude_turnouts: If True, TURNOUT lengths are excluded from totals.
        format: Output format — "md" (default) or "json".
        stations_yaml: Optional path to stations.yaml for mp_scale.  When
            omitted the directory of the .xtc file is searched for a
            *_stations.yaml match; falls back to mp_scale=12.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.
    """
    p = _resolve_plan(path)
    layout = _load_layout(path, layers, groups)
    fmt = _resolve_format(output_path, format)
    v2 = _sd.station_distances_v2(layout)
    if v2 is not None:
        out = _resolve_plan(output_path)
        n_st, n_pairs = _sd.counts(v2)
        unused = [name for name, given in (("route_layer_names", route_layer_names),
                                           ("exclude_turnouts", exclude_turnouts),
                                           ("stations_yaml", stations_yaml)) if given]
        if fmt == "json":
            import json
            out.write_text(json.dumps({"source": "mileposts", **v2,
                                       "options_not_used": unused}, indent=2),
                           encoding="utf-8")
            return (f"Wrote JSON station distance report to {out} "
                    f"({n_st} station(s), {n_pairs} pair(s))")
        note = (f"_{', '.join(unused)} don't apply to milepost distances._"
                if unused else "")
        lines = _sd.markdown(v2, layout.title1 or p.stem, _md_table, note)
        out.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return (f"Wrote station distance report to {out} "
                f"({n_st} station(s), {n_pairs} pair(s))")
    stations = extract_stations(layout)
    results = compute_distances(
        layout,
        layer_categories=layer_categories,
        route_layer_names=route_layer_names,
        exclude_turnouts=exclude_turnouts,
    )
    out = _resolve_plan(output_path)

    # Load mp_scale: explicit arg > auto-discover > default 12
    mp_scale = 12.0
    sy_path: Path | None = None
    if stations_yaml:
        sy_path = _resolve_plan(stations_yaml)
    else:
        # Auto-discover: look for *_stations.yaml or stations.yaml alongside the XTC
        for candidate in p.parent.glob("*_stations.yaml"):
            sy_path = candidate
            break
        if sy_path is None:
            generic = p.parent / "stations.yaml"
            if generic.exists():
                sy_path = generic
    if sy_path is not None and sy_path.exists():
        try:
            mp_scale = load_stations_config(sy_path).mp_scale
        except Exception:
            pass

    scale = layout.scale or "?"
    title = layout.title1 or p.stem
    filter_note = ""
    if route_layer_names:
        filter_note = f" (layers: {', '.join(route_layer_names)})"
    if exclude_turnouts:
        filter_note += " (turnouts excluded)"

    if fmt == "json":
        import json
        payload = {
            "layout": title,
            "scale": scale,
            "mp_scale": mp_scale,
            "route_filter": route_layer_names or "all",
            "exclude_turnouts": exclude_turnouts,
            "stations": [s.name for s in stations],
            "distances": [
                {
                    "from": r.from_station,
                    "to": r.to_station,
                    "distance_model_in": round(r.distance_model_in, 2),
                    "milepost": round(r.distance_model_in / mp_scale, 1) if r.reachable else None,
                    "reachable": r.reachable,
                }
                for r in results
            ],
        }
        out.write_text(json.dumps(payload, indent=2), encoding="utf-8")
        return f"Wrote JSON station distance report to {out} ({len(results)} pairs)"

    # Markdown
    mp_label = f"MP ({int(mp_scale)}in=1MP)" if mp_scale == int(mp_scale) else f"MP ({mp_scale}in=1MP)"
    lines: list[str] = [
        f"# Station Distance Report — {title} ({scale}){filter_note}",
        "",
    ]
    if not stations:
        lines.append(
            "_No stations found. Add NOTE objects with text beginning 'STATION: <name>'._"
        )
    elif not results:
        lines.append("_Only one station found — need at least two to compute distances._")
    else:
        headers = ["From", "To", "Model (in)", mp_label, "Reachable"]
        rows = [
            [
                r.from_station,
                r.to_station,
                f"{r.distance_model_in:.2f}" if r.reachable else "—",
                f"{r.distance_model_in / mp_scale:.1f}" if r.reachable else "—",
                "yes" if r.reachable else "no",
            ]
            for r in results
        ]
        lines.extend(_md_table(headers, rows))
        lines.append("")
        lines.append(
            f"_Stations: {', '.join(s.name for s in stations)}_"
        )

    out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return f"Wrote station distance report to {out} ({len(stations)} station(s), {len(results)} pair(s))"


@mcp.tool()
def get_siding_capacities(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """Report usable track length and car capacity for storage/passing tracks.

    Three sources of capacity data are combined:
      - STORAGE: <ID> notes — freight spurs / miscellaneous storage tracks
      - INDUSTRY: <ID> notes — industry spurs
      - HOUSE_TRACK: <ID> notes — station freight-house / team tracks (coexist with
        passing siding capacity for the same station)
      - L{n}-Passing layers — passing tracks measured automatically and matched to the
        nearest STATION: note (no NOTE object required on the passing track itself)

    The measurement walks connected non-TURNOUT tracks from the nearest endpoint,
    so switch/turnout geometry is excluded.  The Fugate cars-per-real-foot formula
    converts usable length to whole car count.

    Args:
        path: Path to the .xtc layout file (absolute or relative to XTRKCAD_PLANS_DIR).
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.

    Returns a list of dicts with keys:
        name            — marker label (station id for passing, note label for storage)
        kind            — "passing", "storage", "industry", or "house_track"
        nearest_track_id
        length_model_in — usable length in model inches (turnouts excluded)
        length_real_ft  — prototypical feet (scale-dependent)
        max_cars        — whole cars that fit (Fugate formula, no partial)
    """
    p = _resolve_plan(path)
    layout = _load_layout(path, layers, groups)
    results = compute_capacities(layout)
    return [
        {
            "name": r.name,
            "kind": r.kind,
            "nearest_track_id": r.nearest_track_id,
            "length_model_in": round(r.length_model_in, 2),
            "length_real_ft": round(r.length_real_ft, 1),
            "max_cars": r.max_cars,
        }
        for r in results
    ]


# ---------------------------------------------------------------------------
# Tools — SVG visual views
# ---------------------------------------------------------------------------


@mcp.tool()
def write_plan_view(
    config_path: str,
    output_path: str,
    level: int = 0,
    xtc_path: str = "",
) -> str:
    """Generate a top-down SVG plan view from a layout config.

    Draws the room outline, floor plan features (restricted zones, door
    clearances, partitions), and benchwork sections.  Each benchwork section
    is labelled with its short name and elevation.

    Args:
        config_path: Path to the YAML layout config (or benchwork_file path).
        output_path: Destination .svg path.
        level: Deck level to show — 0 = all levels, 1 = Level 1 only, etc.
        xtc_path: Optional path to a .xtc/.xtce file. When given, real track
            geometry (straights, curves, turnouts, turntables) is overlaid on
            top of the benchwork, filtered to the same level(s) via each
            track's layer name (e.g. "L1-Main" -> level 1).

    Returns:
        Absolute path of the written SVG file.
    """
    resolved_xtc = str(_resolve_plan(xtc_path)) if xtc_path else None
    return generate_plan_view(str(_resolve_plan(config_path)), str(_resolve_plan(output_path)),
                              level=level, xtc_path=resolved_xtc)


@mcp.tool()
def write_elevation_view(
    config_path: str,
    output_path: str,
    wall: str = "west",
    levels: list[int] | None = None,
) -> str:
    """Generate a wall-profile elevation SVG from a layout config.

    Shows benchwork cross-sections as seen from outside looking in:
    the along-wall axis is horizontal, height above floor is vertical.
    Bars are drawn at each section's elevation with its thickness shown.

    Args:
        config_path: Path to the YAML layout config.
        output_path: Destination .svg path.
        wall: Which wall to profile — "west", "south", "east", or "north".
        levels: List of deck levels to include, e.g. [1, 2].  None = all.

    Returns:
        Absolute path of the written SVG file.
    """
    return generate_elevation_view(str(_resolve_plan(config_path)),
                                   str(_resolve_plan(output_path)), wall=wall, levels=levels)


# ---------------------------------------------------------------------------
# Resources
# ---------------------------------------------------------------------------


@mcp.resource("xtrkcad://plans")
def list_plans_resource() -> str:
    """List all layout files in XTRKCAD_PLANS_DIR."""
    try:
        files = list_track_plans("")
    except ValueError as err:
        return str(err)
    if not files:
        return f"No .xtc or .xtce files found in {_PLANS_DIR}"
    return "\n".join(files)


# ---------------------------------------------------------------------------
# Annotation and export tools
# ---------------------------------------------------------------------------


@mcp.tool()
def list_labeled_segments(
    path: str,
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> list[dict]:
    """List all annotated track segments found in the layout.

    Scans every text NOTE for STATION:, STORAGE:, INDUSTRY:, HOUSE_TRACK:, and
    REFERENCE: prefixes.  Each match is snapped to the nearest track endpoint
    and returned with annotation type, source, layer info, and snap distance.

    Use this to audit what is labelled before running validate_layout or
    the v1 export. It belongs to the older text annotations: JSON Notes are
    shown rewritten as text. For a layout using the Operating Data
    Conventions, check_conventions lists every note with what's wrong.

    Args:
        path: Path to the .xtc layout file.
        layers: Optional layer names or index numbers. With layers and/or
            groups, only tracks and notes on the selected layers are used.
        groups: Optional Layer Group names (see get_layer_groups); selects
            every layer in each group, combined with layers.
    """
    p = _resolve_plan(path)
    layout = _load_layout(path, layers, groups)
    segments = list_annotated_segments(layout)
    return [
        {
            "annotation_id": s.annotation_id,
            "annotation_type": s.annotation_type,
            "annotation_source": s.annotation_source,
            "note_id": s.note_id,
            "note_text": s.note_text,
            "note_layer": s.note_layer,
            "note_layer_name": s.note_layer_name,
            "nearest_track_id": s.nearest_track_id,
            "nearest_track_kind": s.nearest_track_kind,
            "layer": s.nearest_track_layer,
            "layer_name": s.nearest_track_layer_name,
            "snap_dist_in": round(s.snap_dist, 4),
        }
        for s in segments
    ]


@mcp.tool()
def check_conventions(path: str) -> dict:
    """Check a layout against the Operating Data Conventions (v1).

    The conventions record the railroad as built, as JSON Notes with a
    "kind" (station, industry, yard_track, reference, ...) placed on the
    layout, and Layer Groups. This reports every rule the layout breaks,
    errors first. Rule ids are stable; messages may change.

    The whole layout is always checked: notes refer to each other across
    layers, so a layer subset would report false unknown references.

    Args:
        path: Path to a .xtc or .xtce file.

    Returns:
        {"conventions_version", "layout", "counts": {"error", "warning",
        "info"}, "issues": [{"severity", "rule", "message", "hint",
        "note_id", "layer", "group", "track_id", "x", "y"}]}
    """
    p = _resolve_plan(path)
    issues = _check_conventions(parse_file(p))
    counts = {sev: sum(1 for i in issues if i.severity == sev)
              for sev in ("error", "warning", "info")}
    return {
        "conventions_version": CONVENTIONS_VERSION,
        "layout": str(p),
        "counts": counts,
        "issues": [i.as_dict() for i in issues],
    }


@mcp.tool()
def write_conventions_map(
    path: str,
    output_path: str = "",
    layers: list[str] | None = None,
    groups: list[str] | None = None,
) -> dict:
    """Draw the layout's conventions as an SVG map: the track coloured by
    category (Mainline, Passing, Storage, ... from the Layer Groups), each
    convention note marked and labelled with its kind and id, and each
    check_conventions finding circled in its severity's colour and
    numbered. Below the map, every finding by number, including those
    without a position (Layer Group rules).

    Use it to see where notes sit and what to fix; it doesn't change the
    layout. The check always runs on the whole layout; layers and groups
    only choose what is drawn (handy for one deck of a multi-level layout).

    Args:
        path: Path to the .xtc layout file.
        output_path: Where to write the SVG; default <layout>_conventions_map.svg
                     beside the layout.
        layers: Layer names or indexes to draw.
        groups: Layer Group names to draw.

    Returns:
        {"output_path", "notes" (drawn), "counts": {"error", "warning",
        "info"} (of the findings drawn), "findings_marked", "categories"}
    """
    from xtrkcad_mcp.conventions_map import write_map

    p = _resolve_plan(path)
    layout = parse_file(p)
    scope = _scope_layer_set(layout, layers, groups)
    out = (_resolve_plan(output_path) if output_path
           else p.with_name(f"{p.stem}_conventions_map.svg"))
    return write_map(layout, layout.title1 or p.stem, out, scope)


@mcp.tool()
def apply_conventions(path: str, dry_run: bool = True, tails: dict | None = None) -> dict:
    """Upgrade a layout's notes to the Operating Data Conventions v1.

    Text-prefix notes (STATION:, INDUSTRY:, STORAGE:, REFERENCE:,
    YARD_TRACK:, HOUSE_TRACK:, any case) become JSON Notes in place: same
    note, layer and position. REFERENCE: MP_ZERO becomes the MP 0 anchor. A
    switchback flag (!SWB, or "switchback": true on a JSON station) becomes
    a switchback note on the tail track: the off-main track leaving a main
    turnout through its points, near the station. One candidate is placed;
    with several, they are listed: name the right one with ``tails``. A
    STORAGE: note that looks like a facility (on service track, or named
    like one) is left for you: a facility needs its type.

    Dry run by default: shows every change and what the check would find
    after. Run again with dry_run=False to write it, after a backup.

    Save and close the layout in XTrkCAD before a tool edits it, and open it again after (File > Open): XTrkCAD doesn't lock files, so whichever saves last wins.

    Args:
        path: Path to the .xtc layout file (version 13 or newer: save an
              older one in XTrkCAD 5.4 first).
        dry_run: True (default) shows the changes without writing.
        tails: {station id: tail track id} for a switchback with several
               possible tails, e.g. {"MC": 158}.

    Returns:
        {"written", "backup_path", "changes": [{"note_id", "from", "to",
        "remarks"}], "added": [{"note_id", "note", "track_id",
        "remarks"}], "for_user": [{"note_id", "text", "why"}], "findings"
        (check_conventions' issues after the change), "errors"}
    """
    from xtrkcad_mcp.apply_conventions import apply_plan, plan
    from xtrkcad_mcp.generator import _version_backup
    from xtrkcad_mcp.note_writer import next_object_id, read_layout_lines
    from xtrkcad_mcp.parser import parse_text

    p = _resolve_plan(path)
    lines, layout, err = read_layout_lines(p)
    if err:
        return {"written": False, "errors": [err]}
    first = next_object_id(lines)
    result = plan(layout, first, tails)
    after = apply_plan(lines, result, first)
    issues = _check_conventions(parse_text("\n".join(after) + "\n"))
    backup = None
    written = False
    if not dry_run and (result.changes or result.added):
        backup = _version_backup(p)
        p.write_text("\n".join(after) + "\n", encoding="utf-8")
        written = True
    return {
        "written": written,
        "backup_path": str(backup) if backup else None,
        "changes": result.changes,
        "added": result.added,
        "for_user": result.for_user,
        "findings": [i.as_dict() for i in issues],
        "errors": [],
    }


@mcp.tool()
def validate_layout(path: str, stations_yaml: str = "") -> dict:
    """Check layout NOTE annotations for completeness (the older check).

    For a layout using the Operating Data Conventions (JSON Notes and Layer
    Groups) use check_conventions: it checks every rule. This is the check
    behind export_layout_data(format="v1"), for STATION:/REFERENCE: text
    notes. Reports errors and warnings for:
      - Missing REFERENCE: MP_ZERO note
      - Station entries without STATION: notes (milepost will be null)
      - Notes placed far from any track endpoint

    Passing track capacity is derived from L{n}-Passing layers automatically;
    no SIDING: note is required or checked.

    Args:
        path: Path to the .xtc layout file.
        stations_yaml: Optional path to stations.yaml.  When provided, checks
                       that every station entry has a corresponding STATION: note.
    """
    p = _resolve_plan(path)
    layout = parse_file(p)
    config = load_stations_config(_resolve_plan(stations_yaml)) if stations_yaml else None
    issues = validate_layout_annotations(layout, config)
    errors = [i for i in issues if i.severity == "error"]
    warnings = [i for i in issues if i.severity == "warning"]
    return {
        "layout": str(p),
        "stations_yaml": stations_yaml,
        "error_count": len(errors),
        "warning_count": len(warnings),
        "issues": [
            {
                "severity": i.severity,
                "code": i.code,
                "location_id": i.location_id,
                "message": i.message,
            }
            for i in issues
        ],
    }


@mcp.tool()
def export_layout_data(
    path: str,
    output_path: str = "",
    stations_yaml: str = "",
    format: str = "v2",
    force: bool = False,
) -> dict:
    """Export the layout's operating data to layout_data.json.

    format="v2" (default) writes the general, versioned export of the
    Operating Data Conventions (spec v1, section 8): railroads, subdivisions
    and MP anchors, stations, yard limits, industries, yards, switchbacks,
    facilities and segments, plus the convention check's issues. It is built
    from the layout's JSON Notes and Layer Groups only. While the check finds
    errors nothing is written and the errors are returned, unless force=True.
    Schema: mcp/docs/layout_data_v2.md.

    format="v1" writes the previous format, unchanged, for IOTtrains until it
    imports v2: station mileposts from STATION:/REFERENCE: notes (or
    stations_yaml, the legacy path), siding and house-track lengths,
    industries, segments and yard tracks.

    Args:
        path: Path to the .xtc layout file.
        output_path: Where to write layout_data.json.  Defaults to
                     layout_data.json alongside the .xtc file.
        stations_yaml: v1 only: optional stations.yaml overriding note
                       values.  v2 ignores it (stations.yaml is retired).
        format: "v2" (default) or "v1".
        force: v2 only: write the file even when the check finds errors.
    """
    import json

    if format not in ("v1", "v2"):
        raise ValueError(f"format must be 'v1' or 'v2', not {format!r}")
    p = _resolve_plan(path)
    layout = parse_file(p)
    out = _resolve_plan(output_path) if output_path else p.with_name("layout_data.json")

    if format == "v1":
        config = load_stations_config(_resolve_plan(stations_yaml)) if stations_yaml else None
        data = build_layout_export(layout, config)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(data, indent=2), encoding="utf-8")
        return {
            "output": str(out),
            "stations": len(data["stations"]),
            "industries": len(data["industries"]),
            "segments": len(data["segments"]),
            "warnings": data["warnings"],
        }

    notices = []
    if stations_yaml:
        notices.append("stations_yaml is ignored by the v2 export (stations.yaml is "
                       "retired); the values come from the layout's notes.")
    issues = _check_conventions(layout)
    counts = {sev: sum(1 for i in issues if i.severity == sev)
              for sev in ("error", "warning", "info")}
    errors = [i.as_dict() for i in issues if i.severity == "error"]
    if errors and not force:
        return {"written": False, "output": str(out), "counts": counts,
                "errors": errors, "notices": notices + [
                    "Not written: fix the errors (check_conventions lists them all), "
                    "or pass force=True."]}
    data = build_export_v2(layout, issues)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(data, indent=2), encoding="utf-8")
    return {"written": True, "output": str(out), "counts": counts,
            "errors": errors, "notices": notices}



@mcp.tool()
def make_timetable(path: str, operations: str, output_path: str = "") -> dict:
    """A simple timetable for the layout, from an operations file.

    Tutorial-level (operating-conventions tutorial, chapter 13). The layout
    gives the stations, their MPs, the yard-limit zones and the car spots;
    ``operations`` (YAML or JSON, schema_version 1) gives the fast clock, the
    track speeds, how long a stop takes and the trains: see
    xtrkcad_mcp/timetable.py. Like export_layout_data, nothing is made while
    the convention check finds errors; warnings and info don't stop it.

    Returns each train's stops (arrive, depart; a pass has only the passing
    time), its running time in fast-clock and real minutes, the scale speed
    a model must run at to keep the timetable (model_mph), and the timetable
    as a Markdown table, also written to ``output_path`` when given.

    Args:
        path: Path to the .xtc layout file.
        operations: Path to the operations file (.yaml, .yml or .json).
        output_path: Optional path for the Markdown timetable.
    """
    import json

    import yaml

    from xtrkcad_mcp.timetable import TimetableError, build_timetable

    p = _resolve_plan(path)
    layout = parse_file(p)
    text = _resolve_plan(operations).read_text(encoding="utf-8")
    ops = json.loads(text) if operations.endswith(".json") else yaml.safe_load(text)
    issues = _check_conventions(layout)
    errors = [i.as_dict() for i in issues if i.severity == "error"]
    if errors:
        return {"made": False, "errors": errors, "notices": [
            "No timetable: fix the errors (check_conventions lists them all)."]}
    try:
        result = build_timetable(build_export_v2(layout, issues), ops or {})
    except TimetableError as exc:
        return {"made": False, "errors": [], "notices": [str(exc)]}
    if output_path:
        out = _resolve_plan(output_path)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(result["table"] + "\n", encoding="utf-8")
        result["output"] = str(out)
    return {"made": True, **result}

# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------


def main() -> None:
    mcp.run()


if __name__ == "__main__":
    main()
