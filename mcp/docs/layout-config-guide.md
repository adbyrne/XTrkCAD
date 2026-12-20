# Layout Config Guide

This guide builds a layout from a description of the room: the **Hillside Division**, a
simple two-deck HO layout in a 12×16 ft room. By the end you will have an XTrkCAD `.xtc` file
with the room, the benchwork and the track already laid, and you will know how to describe your
own room the same way.

**What the MCP server is.** The XTrkCAD MCP server is a set of tools your AI assistant
(Claude) can use on your layout files: generate them, read them, check them, write reports and
drawings. MCP, the Model Context Protocol, is how an assistant connects to tools like these.
The server only works on files; XTrkCAD itself is unchanged by it.

**What you type.** You talk to the assistant in plain words, the way you'd ask a person.
Each step in this guide shows a request you could type, and the tool the assistant runs for it:

> **You:** *Generate the Hillside layout from hillside_division.yaml.*

*The assistant runs:*

```
generate_layout("hillside_division.yaml", "hillside_division.xtc")
```

You type **only the request**, in your own words: the ones here are examples, not commands to
learn. You never type the tool call. It is shown so you know which tool does the job and what it
was given; the assistant shows each call it makes too, and what came back. The tools and their
arguments are listed in [Appendix A](#appendix-a-the-tools).

---

## Before you begin

### What you need

- **XTrkCAD 5.4**, to open the layouts. A current development build works; its parameter
  files also supply the turnouts the track plan uses.
- **An AI assistant that runs on your computer and can use MCP servers**: the Claude Desktop
  app, or Claude Code. The server runs on your computer and works on the files there, so the
  assistant has to run there too: the claude.ai web page and the phone apps can't reach it, and
  without the server Claude can only describe a layout, not write one. Check Anthropic's plans
  for what your account includes.
- **[uv](https://docs.astral.sh/uv/getting-started/installation/)**, which installs the
  server (and the Python it needs).

None of it is needed to *read* this guide, or to follow it by hand: the Hillside files below
are ordinary text files, and everything the tools do can also be done in XTrkCAD.

### 1. Install the server

On the project's GitHub Releases page, the **latest-mcp** prerelease (or a tagged MCP
release) has the package, `xtrkcad_mcp-<version>-py3-none-any.whl`. Download it, then in a
terminal (Windows: Command Prompt, PowerShell or an MSYS2 shell):

```sh
uv tool install ~/Downloads/xtrkcad_mcp-<version>-py3-none-any.whl
```

(Windows Command Prompt: `uv tool install %USERPROFILE%\Downloads\xtrkcad_mcp-<version>-py3-none-any.whl`.)
To install a newer version later, add `--force`.

That gives you the program `xtrkcad-mcp`. To see the folder it is in, run

```sh
uv tool dir --bin
```

You need that folder's full path in step 3. It is usually:

| System | Folder |
|---|---|
| Linux, macOS | `~/.local/bin` (`/home/you/.local/bin`, `/Users/you/.local/bin`) |
| Windows | `C:\Users\you\.local\bin` |

**Windows with MSYS2:** uv is a Windows program, so it installs into your *Windows* home,
`C:\Users\you\.local\bin`, even when you run it from an MSYS2 (UCRT64, MINGW64) shell, not into
`C:\msys64\home\you\.local\bin`. The program is `xtrkcad-mcp.exe` there.

To run the server from a source checkout instead, see the [README](../README.md).

### 2. Choose your layouts folder

The tools read and write files in one folder, your **layouts folder**. In this guide a file
name like `hillside_division.xtc` means that folder; a full path works too. Use the folder
your layouts are already in, or make a new one, say `Layouts` in your home folder. The tools
only change the files you ask them to, and back up a layout before they change it
(`hillside_division_v1.xtc`, `_v2`, ...). Reports and drawings are new files; one of the same
name is replaced.

Note its full path, e.g. `/home/you/Layouts`, `/Users/you/Layouts` or `C:\Users\you\Layouts`.
On Windows with MSYS2, a folder in your MSYS2 home is `C:\msys64\home\you\Layouts`
(`cygpath -w ~/Layouts` prints it).

### 3. Connect the server to your assistant

The assistant starts the server itself. It needs the server program's full path (step 1) and,
as `XTRKCAD_PLANS_DIR`, your layouts folder (step 2).

**Claude Desktop.** The settings are in a file, `claude_desktop_config.json`:

| System | File |
|---|---|
| Windows | `%APPDATA%\Claude\claude_desktop_config.json` (`C:\Users\you\AppData\Roaming\Claude\...`) |
| macOS | `~/Library/Application Support/Claude/claude_desktop_config.json` |

The app opens it for you: **Settings > Developer > Edit Config** (the menus move between
versions of the app; look for "Developer" or "Local MCP servers"). Then:

1. **Quit Claude Desktop completely** first. Closing its window isn't enough: it keeps
   running (Windows: right-click its icon in the taskbar's notification area > Quit, or end it
   in Task Manager; macOS: Claude > Quit Claude). A copy still running can write its own
   settings over your change when it closes.
2. Add an `"mcpServers"` entry at the **top level** of the file, beside what is already there
   (such as `"preferences"`), not inside it. On Windows, with each backslash doubled:

   ```
   {
     "mcpServers": {
       "xtrkcad": {
         "command": "C:\\Users\\you\\.local\\bin\\xtrkcad-mcp.exe",
         "env": {
           "XTRKCAD_PLANS_DIR": "C:\\Users\\you\\Layouts"
         }
       }
     },
     "preferences": {
       ...what was there before...
     }
   }
   ```

   On macOS:

   ```json
   {
     "mcpServers": {
       "xtrkcad": {
         "command": "/Users/you/.local/bin/xtrkcad-mcp",
         "env": {
           "XTRKCAD_PLANS_DIR": "/Users/you/Layouts"
         }
       }
     }
   }
   ```

   Put your own paths in. If the file had nothing else in it, write it like the macOS one,
   with no `"preferences"` (and no comma after the `"mcpServers"` block).
3. Start Claude Desktop again.

**Claude Code**, in a terminal:

```sh
claude mcp add xtrkcad -s user -e XTRKCAD_PLANS_DIR=$HOME/Layouts -- xtrkcad-mcp
```

Run `/mcp` in Claude Code after a change.

**Where XTrkCAD is.** The server reads XTrkCAD's turnouts from its parameter files. It finds
them in the usual install folders: on Linux, on macOS (the archive unpacked into
`~/Applications/XTrkCAD`, or MacPorts) and on Windows (`C:\Program Files\XTrkCAD`). If XTrkCAD
is somewhere else, for example a development build in `C:\xtrkcad-dev`, add
`XTRKCAD_PARAMS_DIR` with that folder: a second entry in `"env"`,

```json
         "env": {
           "XTRKCAD_PLANS_DIR": "C:\\Users\\you\\Layouts",
           "XTRKCAD_PARAMS_DIR": "C:\\xtrkcad-dev"
         }
```

or `-e XTRKCAD_PARAMS_DIR=...` in the `claude mcp add` line. The install folder, its
`share\xtrkcad-5.4.0` folder or the `params` folder inside that all work.

### 4. Check the connection

Ask your assistant:

> **You:** *Check the XTrkCAD server's setup.*

*The assistant runs:*

```
check_setup()
```

It answers with the server's version, the layouts folder it uses and how many layouts are in
it, and where it found XTrkCAD's parameter files, and it lists anything wrong in words, such
as a layouts folder that doesn't exist. If the assistant says it has no such tool, the server
isn't connected: see [Troubleshooting](#troubleshooting).

### 5. Get the Hillside files

The Hillside layout is described by four small text files (YAML), which this guide explains
one by one. You don't have to type them: the release page has them ready in
`hillside-tutorial-files.zip`, with the operations file Part 2 uses. Unzip it into your layouts
folder. The tools turn these descriptions into the `.xtc` layout; later you copy them and change
them to describe your own room.

| File | Purpose |
|------|---------|
| `hillside_division.yaml` | Top-level config: scale, levels, the names of the other three files |
| `hillside_floor_plan.yaml` | Room geometry: walls, doors, partitions, restricted areas |
| `hillside_benchwork.yaml` | Physical benchwork: shelf shapes, elevations, thicknesses |
| `hillside_track_plan.yaml` | Track plan: the main, the yard, the stations and their spurs |

(In the source tree they are in `mcp/tests/fixtures/`.)

All four files use the same coordinate system: **origin (0, 0) at the SW corner of the room, X
increases east, Y increases north, dimensions in model inches** (1 inch in the file = 1 inch on
the physical layout).

**XTrkCAD and the tools share the files, not a live connection.** The tools read what is
saved on disk, so save in XTrkCAD before you ask for a check. When a tool changes a layout,
save and close it in XTrkCAD first, and open it again after (**File > Open**): XTrkCAD doesn't
lock files, so whichever saves last wins.

---

## A first run

Before the details, the whole trip in four requests. With the Hillside files in your layouts
folder:

> **You:** *Check hillside_division.yaml.*

*The assistant runs:* `load_layout_config("hillside_division.yaml")`. It reads the four files
and answers with a summary (scale, levels, room size, benchwork sections) or with what is wrong
in them.

> **You:** *Generate the Hillside layout from it, then lay its track plan.*

*The assistant runs:* `generate_layout("hillside_division.yaml", "hillside_division.xtc")`, then
`generate_track_plan("hillside_division.yaml", "hillside_division.xtc")`. The first writes the
room, the benchwork and the layers; the second lays the main, the yard, the sidings and spurs,
turnouts included.

> **You:** *Draw a plan view of level 1 with the track.*

*The assistant runs:* `write_plan_view("hillside_division.yaml", "hillside_plan_l1.svg",
level=1, xtc_path="hillside_division.xtc")`. Open the `.svg` file in a web browser.

Then open `hillside_division.xtc` in XTrkCAD (**File > Open**).

![The Hillside layout in XTrkCAD: the yard and Alder on the west wall, Birch on the north, Cedar on the east](images/tutorial/hillside-level1.png)

That is the layout Part 2 makes operable. Sections 1 to 3 explain the files you just used, so
you can write your own; sections 4 and 5 the tools that turn them into a layout.

---

## 1. Top-level config

`hillside_division.yaml` is the entry point.  Open it and you will see:

```yaml
name: Hillside Division
scale: HO

floor_plan_file: hillside_floor_plan.yaml
benchwork_file:  hillside_benchwork.yaml

mainline: single
curve_radius: 20in
track_plan_file: hillside_track_plan.yaml
switch_size: "#6"
levels: 2
```

**`name` and `scale`** are required.  Scale sets the default minimum curve
radius, and the car length and track spacing the track plan uses (section 5).
Accepted scale names: `Z N TT HO S O G I Nn3 HOn3 On3 Sn3`.

**`floor_plan_file` and `benchwork_file`** load the room geometry and benchwork
plan from separate files.  Splitting them lets you share one floor plan across
several layout variants (a different track plan for each `.yaml`, all pointing at
the same `hillside_floor_plan.yaml`).  You can also write the floor plan and
benchwork inline using `floor_plan:` and `benchwork:` keys — useful for quick
experiments — but separate files are easier to maintain.

**`levels: 2`** tells the generator to create two sets of track layers plus the
Floor layer.  Each physical level gets seven layers:

| Layer name     | Purpose                            | Fugate category |
|----------------|------------------------------------|-----------------|
| `Ln-Main`      | Main line                          | mainline        |
| `Ln-Passing`   | Passing sidings                    | passing         |
| `Ln-Storage`   | Storage sidings / industry track   | storage         |
| `Ln-Staging`   | Staging yard                       | staging         |
| `Ln-Connecting`| Helix / ramp to adjacent level     | connecting      |
| `Ln-Service`   | Loco service, turntable leads      | service         |
| `Ln-Benchwork` | Benchwork outlines (filled polygons)| ignore         |

For a 2-level layout the layers are: Floor (0), L1-Main (1) … L1-Benchwork (7),
L2-Main (8) … L2-Benchwork (14).  The `get_operation_density` tool recognises
these names automatically — no manual category mapping needed.  Set `levels: 1`
for a single-deck layout.

**Sub-divisions on the same deck** (e.g. a connecting railroad's own staging
yard) can use an extra name segment: `L1-CO-Main`, `L1-CO-Passing`,
`L1-CO-Staging`.  Both `write_plan_view`'s level grouping and
`get_operation_density`'s category detection match on the leading `Ln-`
prefix and the trailing category segment respectively, so the middle
segment (`CO`) is free-form and doesn't need to be registered anywhere.

**Controlling which track-type layers are generated:**

By default all six Fugate track-type layers are created for every deck.  To
generate a subset, add `track_types:` to your config:

```yaml
track_types:
  - Main
  - Storage
  - Staging
```

To give each track type a distinct color in the Layers dialog (instead of one
color per deck), add:

```yaml
distinct_track_colors: true
```

The default per-type colors when `distinct_track_colors: true` are: Main=black,
Passing=teal, Storage=dark red, Staging=dark blue, Connecting=olive,
Service=dark gray.

The operation density report includes a **Track by Level** breakdown in addition
to the overall by-category totals.  This lets you see how each deck contributes
to mainline footage, car capacity, and turnout count — useful when balancing
operations across a multi-deck layout.  Helix or ramp track can be assigned to
a special pseudo-level (e.g. `L1H-Connecting`) and will appear as its own row.

**`mainline`, `curve_radius`, `switch_size`** are optional.  If you omit
`curve_radius` the generator uses the scale minimum (18 in for HO);
`curve_radius` is also the track plan's default radius.

**`track_plan_file`** names the track plan that `generate_track_plan` lays
along the benchwork, once the room and benchwork are in place (section 5).

---

## 2. Floor plan

`hillside_floor_plan.yaml` describes the physical room.  The Hillside room is a
simple 12×16 ft (144×192 in) rectangle with one door, one partition, and one
restricted area.

### Rooms

```yaml
rooms:
  - name: main
    x: 0in
    y: 0in
    width: 144in   # 12 ft east-west
    depth: 192in   # 16 ft north-south
```

A `rooms:` list defines the usable floor area.  Each room is a named rectangle.
`x`/`y` is the SW corner of the room within the total space; `width` runs
east–west, `depth` runs north–south.  All lengths accept a unit suffix —
`144in`, `12ft`, or a bare `144` (bare numbers are treated as inches).

When a floor plan is present the room bounding box is derived automatically, so
you do not need a separate `room: 12x16` key in the top-level config.

Multi-room layouts simply add more entries to the list.  Give each room a
distinct `name` — doors reference rooms by name.

### Doors

```yaml
doors:
  - room: main
    wall: east
    from: 36in
    width: 36in
    swing: inward
    clearance: 36in
```

This door is in the east wall of the `main` room.  `from: 36in` is the offset
from the *south* end of that wall (the lower-coordinate end).  `width: 36in` is
the opening width.

`swing: inward` tells the generator to draw a clearance zone inside the room so
you remember not to place benchwork in the door swing arc.  `clearance: 36in`
is the depth of that arc; if you omit it, it defaults to the door width.  Valid
swing values: `inward`, `outward`, `both`, `none`.

In the generated `.xtc` the clearance zone appears as a light-gray filled
polygon on the Floor layer.

### Partitions

```yaml
partitions:
  - label: furnace_wall
    x0: 92in
    y0: 0in
    x1: 92in
    y1: 36in
    thickness: 4in
```

A partition is a partial wall that does not follow a room perimeter — a knee
wall, a column, a stub wall closing off a utility corner.  `x0`/`y0` and `x1`/`y1` are
its endpoints; `thickness` is the wall depth.  The generator renders it as a
medium-gray filled rectangle on the Floor layer.

The Hillside furnace wall runs from (92, 0) to (92, 36) — a 36-inch vertical
stub closing off the furnace corner (the restricted area below) from the room.
The rectangle is drawn east of `x0`, so it fills x=92 to 96.

If a door opening falls along a partition the generator automatically cuts a gap
in the rendered wall — both in the `.xtc` Floor layer and in `write_plan_view`'s
SVG plan view, which share the same gap-cutting geometry
(`partition_door_openings()` in `config.py`). The gap is cut regardless of
`swing`: even a `swing: none` doorway (no door hardware, just an opening) is
still a hole in the wall, not a solid one.

### Restricted areas

```yaml
restricted:
  - label: furnace_corner
    x: 96in
    y: 0in
    width: 48in
    depth: 36in
    reason: HVAC unit
```

Restricted areas are no-go zones — HVAC units, stairs, structural columns,
electrical panels.  `x`/`y` is the SW corner; `width` and `depth` give the
size.  The `reason` field is informational only.  The generator renders the zone
as a light-gray polygon on the Floor layer alongside the door clearance zones.

For non-rectangular zones you can supply an explicit `vertices:` list instead of
`x`/`y`/`width`/`depth`.

---

## 3. Benchwork

`hillside_benchwork.yaml` is a YAML list — each entry is one physical benchwork
section.  Every entry has at minimum a `label`, `level`, and `shape`.

### Coordinate note

Benchwork is placed in the same coordinate system as the floor plan.  Sections
are free-floating; they are not attached to walls.  The floor plan is reference
geometry for your planning — benchwork placement is your design decision.

### Required fields

```yaml
- label: west_wall
  shape: rect
  level: 1
  elevation: 40in
  thickness: 3.5in
  x: 0
  y: 0
  width: 24
  length: 168
```

| Field | Meaning |
|-------|---------|
| `label` | Unique name for this section (used in reports) |
| `shape` | One of `rect`, `rotated_rect`, `polygon`, `arc`, `spline` |
| `level` | Deck number, 1-based.  Controls which XTrkCAD layer the polygon lands on. |
| `elevation` | Height of the **top surface** above the floor, real inches.  Track elevation is always above benchwork elevation — benchwork is the physical base, not the track surface itself. |
| `thickness` | Board depth below the top surface, real inches.  Used in elevation reports and section drawings.  Typical values: 3½" for a single-deck main frame, 1½" for an upper-deck shelf. |

### Shape types

**`rect`** — axis-aligned rectangle.  `x`/`y` is the SW corner; `width` runs
east–west; `length` runs north–south.

```yaml
- label: west_wall
  shape: rect
  level: 1
  elevation: 40in
  thickness: 3.5in
  x: 0
  y: 0
  width: 24        # 2 ft deep into room
  length: 168      # y=0 to y=168 (meets the north shelf)
```

**`rotated_rect`** — rectangle rotated about its centre.  Use this for 45°
corner modules.  `cx`/`cy` is the centre; `rotation` is counter-clockwise
degrees.  The hypotenuse of a 45° corner module with shelf depth *d* has length
*d* × √2 (e.g. a 26-inch shelf → 36.8-inch diagonal).

```yaml
- label: sw_corner
  shape: rotated_rect
  level: 1
  elevation: 40in
  thickness: 3.5in
  cx: 26
  cy: 26
  width: 24        # narrow dimension
  length: 36       # hypotenuse of 26×26 right triangle
  rotation: 315
```

**`polygon`** — arbitrary shape given as an explicit vertex list.  Use for
right-angle corner fills and any irregular outline.  The key is `vertices:`, not
`points:`.

```yaml
- label: se_corner_fill
  shape: polygon
  level: 2
  elevation: 58in
  thickness: 1.5in
  vertices:
    - [125, 176]
    - [97,  176]
    - [125, 204]
```

**`arc`** — curved shelf approximated as a closed polygon at 2°/step.  `cx`/`cy`
is the arc centre; `radius` is the centreline radius; `width` is the radial
shelf depth; `start_angle` and `sweep_angle` are in degrees.

```yaml
- label: curved_corner
  shape: arc
  level: 1
  elevation: 40in
  thickness: 3.5in
  cx: 144
  cy: 0
  radius: 24
  width: 18
  start_angle: 90
  sweep_angle: 90
```

**`spline`** — a narrow strip following a polyline centreline, useful for
peninsula spines or connecting runs that follow a track path.  `points:` (not
`vertices:`) defines the centreline; `width` is the strip width.  The generator
builds a miter-joined offset polygon from the centreline.

```yaml
- label: peninsula_spine
  shape: spline
  level: 1
  elevation: 36in
  thickness: 3.5in
  width: 12
  points:
    - [60,  96]
    - [120, 96]
    - [180, 96]
```

### The Hillside benchwork

The Hillside Division uses `rect` for its three Level 1 wall shelves, a U
around the west, north and east walls.  The north shelf runs the full width of
the room; the west and east shelves run up to it, so no two sections overlap:

```yaml
- label: north_wall
  shape: rect
  level: 1
  elevation: 40in
  thickness: 3.5in
  x: 0
  y: 168           # 192 - 24 = 168 (24 in from north wall)
  width: 144       # x=0 to x=144, the full width
  length: 24
```

The east wall shelf starts at y=72 to leave headroom above the entry door:

```yaml
- label: east_wall
  shape: rect
  level: 1
  elevation: 40in
  thickness: 3.5in
  x: 120           # 144 - 24 = 120 (24 in from east wall)
  y: 72            # starts above door clearance zone
  width: 24
  length: 96       # y=72 to y=168 (meets the north shelf)
```

The two Level 2 sections demonstrate the `elevation:` field — same footprint as
the L1 north and east walls but 18 inches higher:

```yaml
- label: north_wall_l2
  shape: rect
  level: 2
  elevation: 58in  # 40 + 18 in separation
  thickness: 1.5in
  x: 0
  y: 178           # 192 - 14 = 178 (14 in deep at upper deck)
  width: 144
  length: 14

- label: east_wall_l2
  shape: rect
  level: 2
  elevation: 58in
  thickness: 1.5in
  x: 130           # 144 - 14 = 130
  y: 72
  width: 14
  length: 106
```

### Outer-edge connection rule

When a corner module meets a wall shelf, extend the wall shelf to the corner
module's *outer toe* — the outermost face that touches the wall — not just to
the inner face.  This keeps the outer edge of the benchwork visually continuous
at the wall face.  In the Hillside example the west and east shelves run up to
the north shelf (y=168), and the north shelf runs the full width to both walls,
so the outer edge is continuous along every wall.

---

## 4. Generating the .xtc file and views

Once the files describe the room, the benchwork and the track you want, the tools
turn them into a layout and into drawings to check it by. Appendix A lists every tool.

**Check the files first:**

> **You:** *Check hillside_division.yaml.*

*The assistant runs:*

```
load_layout_config("hillside_division.yaml")
```

The answer is a summary of the layout to be made, or what is missing (with the question to
answer for each) and any warnings, such as a benchwork file that isn't there.

**Generate the layout:**

> **You:** *Generate the Hillside layout from hillside_division.yaml.*

*The assistant runs:*

```
generate_layout("hillside_division.yaml", "hillside_division.xtc")
```

If `hillside_division.xtc` already exists it is backed up first, as
`hillside_division_v1.xtc`, `_v2`, and so on.

**Draw plan views**, one per deck:

> **You:** *Draw plan views of level 1 and level 2.*

*The assistant runs:*

```
write_plan_view("hillside_division.yaml", "hillside_plan_l1.svg", level=1)
write_plan_view("hillside_division.yaml", "hillside_plan_l2.svg", level=2)
```

Ask for "all levels" to get every deck on one view (`level=0`). Once there is track, ask for
it "with the track": the view then draws the straights, curves, turnouts and turntables of each
deck from the `.xtc` on top of the benchwork (`xtc_path="hillside_division.xtc"`). Without it
the view shows the benchwork only, which is all there is before section 5.

**Draw elevation views**, one per wall:

> **You:** *Draw the west and south wall elevations.*

*The assistant runs:*

```
write_elevation_view("hillside_division.yaml", "hillside_elev_west.svg",  wall="west")
write_elevation_view("hillside_division.yaml", "hillside_elev_south.svg", wall="south")
```

Name a deck to draw only that one ("level 1 only": `levels=[1]`). The walls are `west`,
`south`, `east` and `north`.

**List the benchwork:**

> **You:** *Write a benchwork report for Hillside.*

*The assistant runs:*

```
write_benchwork_report("hillside_division.yaml", "hillside_benchwork.txt")
```

Every section by level, with its extent and approximate area; ask for HTML or Markdown to get
it as a table.

Open the SVG files in any web browser to review the benchwork before you go on.

Open the `.xtc` in XTrkCAD.  The Floor layer (0) shows the room perimeter,
door clearance zones, the furnace wall partition, and the HVAC restricted area.  The
L1-Benchwork layer (7) shows Level 1 shelf outlines.  The L2-Benchwork layer
(14) shows Level 2 shelves.  Layers 1–6 (L1-Main through L1-Service) and 8–13
(L2-Main through L2-Service) are ready for track placement.  Use the Layers
dialog to toggle each level or track type independently.

The file also defines **Layer Groups** (Manage → Layer Groups in XTrkCAD):
one per track type across all decks (`Mainline` holds L1-Main and L2-Main,
`Staging` holds L1-Staging and L2-Staging, and so on) and, on a multi-deck
layout, one per deck (`Level 1`, `Level 2`).  Use them in XTrkCAD to show,
select or report on a whole category or deck at once.  The category groups
also tell `get_operation_density` how to classify track (see section 6).

The generated file uses XTrkCAD's current file format (`VERSION 13`), so it
needs XTrkCAD 5.4 or later.

**Adding track-type layers to an existing file:**

If you started placing track before running `generate_layout` with the current
config, or if you have a hand-built `.xtc`, use `add_track_layers` to inject
the standard layers without disturbing any existing track:

> **You:** *Add the standard track layers to my_layout.xtc.*

*The assistant runs:*

```
add_track_layers("my_layout.xtc")
```

The tool detects the number of levels from existing `Ln-*` layer names, adds
any missing layers (skipping ones already present), and backs up the file
before writing.  To set the number of levels yourself, say so ("... with 2 levels":
`levels=2`).

**Fixing benchwork in a hand-drawn layout:**

If you drew your own room walls and started placing track before generating
benchwork, or if you later revised the benchwork YAML (e.g. extended a corner
module), use `merge_benchwork` to replace only the floor/benchwork fill objects
while leaving all track and NOTE objects intact:

> **You:** *Replace the benchwork in my_layout.xtc with the one in my_layout_config.yaml.*

*The assistant runs:*

```
merge_benchwork("my_layout.xtc", "my_layout_config.yaml")
```

The existing file must already have `Floor` and `L{n}-Benchwork` layers — use
`add_track_layers` first if they're missing.  The tool backs up the file
(to `_v1.xtc`, `_v2.xtc`, etc.) then writes the merged output in-place.  Room
wall DRAWs (Q3 type) are also preserved.

To keep the original as it is, ask for the result in a new file ("... and save it as
my_layout_fixed.xtc"): the assistant passes that name as a third argument.

**Renaming custom layer names to standard names:**

If you placed track using your own layer names and want op-density
auto-categorization to work without always passing a `layer_categories` dict,
use `rename_layers` to update the names in-place:

> **You:** *In my_layout.xtc, rename layer "My Yard" to L1-Staging and "Upper Main" to L2-Main.*

*The assistant runs:*

```
rename_layers("my_layout.xtc", {"My Yard": "L1-Staging", "Upper Main": "L2-Main"})
```

Layer IDs and all track object references stay unchanged — only the display
name in the LAYERS record is updated.  The tool returns `renamed` (applied
pairs) and `not_found` (names that weren't in the file) so you can verify
the result.  After renaming, `get_operation_density` will auto-categorize
using the standard suffix rules with no extra arguments.

---

## 5. Laying the track plan

`hillside_division.yaml` names a fourth file, `track_plan_file:
hillside_track_plan.yaml`.  It describes the track you want, not its geometry:
which shelves the main runs along, a yard at the start, and a station on each
wall.  `generate_track_plan` works out the curves, turnouts and track and adds
them to the `.xtc` from `generate_layout`:

> **You:** *Lay the Hillside track plan.*

*The assistant runs:*

```
generate_track_plan("hillside_division.yaml", "hillside_division.xtc")
```

The Hillside plan is a single-track main from a stub yard at the south end of
the west wall, north to Alder, east along the north wall through Birch, and
south down the east wall to Cedar, the end of the line, short of the door:

```yaml
level: 1
curve_radius: 20in
turnout: "PECO Code 83 #6"     # from XTrkCAD's parameter files, both hands
track_offset: 12in             # the main's distance from the wall

route:                         # the main line, in order, along these shelves
  - west_wall
  - north_wall
  - east_wall

yard:                          # stub yard at the start of the route
  id: HY
  name: Hillside Yard
  tracks: 3
  track_length: 6 cars
  side: room

stations:
  - id: AL
    name: Alder
    shelf: west_wall
    siding: 5 cars
    siding_side: room
    spurs:
      - {id: AL_FEED, name: Alder Feed Mill, length: 3 cars, side: wall,
         points_toward: start}
      - {id: AL_TEAM, name: Alder team track, kind: team_track, length: 2 cars,
         side: wall, points_toward: end}
  # ... Birch on the north wall, Cedar (terminus: true) on the east wall
```

| Key | Meaning |
|-----|---------|
| `level` | The deck the track goes on; every shelf in `route` must be on it |
| `curve_radius` | The corner curves and the curves back to parallel after a turnout (default: the top-level `curve_radius`) |
| `turnout` | Manufacturer and number, matched against XTrkCAD's parameter files: `"PECO Code 83 #6"` finds the #6 left and right hand turnouts |
| `track_offset` | The main's distance from the wall (default: the shelf's centre) |
| `track_spacing` | Between parallel tracks (default 2 in in HO, scaled for other scales) |
| `clearance` | Track centres this far apart clear each other: a car standing beyond the clearance point doesn't foul the other track (default 13 ft scaled, 1.79 in in HO) |
| `route` | The shelves the main runs along, in order.  It starts at the first shelf's far end and ends at the last one's; each corner gets a curve |
| `yard` | A stub yard at the start: `tracks`, `track_length` (what the shortest track holds), `side` |
| `stations` | One per shelf: `siding` (what the siding holds), `siding_side`, optional `at` (from the shelf's start; default centred), `spurs`.  `terminus: true` makes it the end of the line: the siding becomes a runaround with `tail` of plain track beyond it |
| `spurs` | `kind` (`industry`, `team_track` or `facility`, with a facility `type`), `length` (what the spur holds), `side`, and `points_toward`: which end of the line the turnout's points face |

Lengths take `in`, `ft` or `cars` (one car is the scale's car length, 6 in in
HO).  A side is `wall` or `room`, or `left`/`right` of the direction of travel.

A siding, spur or yard track's length is what it **holds**: the track between its
**clearance points**, where it is far enough from the track it leaves that cars on
the two clear each other (`clearance`, 13 ft between centres on the prototype).
A car standing nearer the switch fouls the other track.  For a Peco #6 in HO the
clearance point is 13.95 in from the points, about a car length past the frog;
the tool builds each track long enough to hold what you asked between its
clearance points, and reports for each `capacity_in`/`capacity_cars` (what it
holds), `clear_in` (its straight part) and `clearance_in`.

The main goes on `L1-Main` with the turnouts it runs through, sidings on
`L1-Passing`, the yard and industry spurs on `L1-Storage`, and facility spurs on
`L1-Service`.  A spur on the other side from a siding sits beside it; on the same
side the two run end to end.

When something doesn't fit, nothing is written, and the error says what and by
how much, e.g. `station BI: needs 99.9 in on shelf north_wall, 80.0 in free
there` for a 12-car siding.  A layout that already has track on the plan's level is refused, so
generate the layout again to start over.  Version 1 of the tool takes straight
(rectangular) shelves along the walls, meeting at right angles, with one
station per shelf.

**Check the track.** Open the `.xtc` in XTrkCAD and look at it, then use its
**Reports** menu: **Gaps** (ends that should meet but don't, with a maximum gap
to choose), **Kinked Joints** (tracks that meet at an angle), **Short Tracks**
(filler pieces too short to be useful) and **Track Clearance** (tracks drawn
closer than they can run). The MCP has a simpler
`write_gaps_report` and `find_unconnected_endpoints`; the app's reports are the
fuller check, and they show each place on the layout. A plan from
`generate_track_plan` passes them (turnouts that stand back to back are butted,
with no filler between them); one you drew or changed by hand is worth checking
every time.

---

## 6. Next: operating data

The layout from sections 1–5 has its room, benchwork and track.  To operate it,
the layout file also records its railroad as built: stations, industries, yards,
mileposts and which layers are main track.  That's the job of the
[Operating Data Conventions](operating-conventions.md): JSON Notes placed on the
track and Layer Groups, which `check_conventions` checks and
`export_layout_data` writes out as `layout_data.json`
([schema](layout_data_v2.md)).  [Part 2, the operating-conventions
tutorial](operating-conventions-tutorial.md), picks up the Hillside layout where
this guide leaves it.

### Reporting on part of a layout

Most read and report tools take two optional arguments that limit them to part
of the layout: `layers` (layer names or index numbers) and `groups` (Layer
Group names).  Only tracks and notes on the selected layers are used.  This is
how one file holding two railroads (here with Layer Groups `Eastern` and `Western`)
gets a separate report for each:

> **You:** *Which Layer Groups does my_layout.xtc have? Then write an HTML layout report for
> the Eastern only, and give me the station distances on the Western.*

*The assistant runs:*

```
get_layer_groups("my_layout.xtc")
write_layout_report("my_layout.xtc", "eastern_report.html", format="html",
                    groups=["Eastern"])
get_station_distances("my_layout.xtc", groups=["Western"])
```

`get_operation_density` classifies each layer, in this order: an explicit
`layer_categories` entry, a Layer Group named after a category (`Mainline`,
`Passing`, `Storage`, `Staging`, `Connecting`, `Service`), then the layer
name's suffix (`L1-Staging`, `L2-CO-Passing`).  Anything else counts as
mainline.

---

## Quick-start checklist

1. Copy the four Hillside YAML files (from `hillside-tutorial-files.zip`, see "Before you begin") to a new folder and rename them for your layout.
2. Edit the floor plan: adjust room size, door position, any partitions or restricted areas.
3. Sketch your benchwork plan on paper, then translate it to benchwork sections in the YAML — one entry per physical shelf module.
4. Set `elevation:` and `thickness:` on every section.
5. Set `levels:` in the top-level config to match your deck count.
6. Generate the `.xtc` and open it in XTrkCAD to verify the floor plan and benchwork look right before placing any track.
7. Write the track plan and ask the assistant to lay it (`generate_track_plan`), then open the `.xtc` in XTrkCAD and refine the plan from there.

---

## Troubleshooting

**The assistant has no XTrkCAD tools** (it says it can't read or write files, or has no such
tool). The server isn't connected:

- The claude.ai web page and the phone apps can't use it; use Claude Desktop or Claude Code
  on the computer the layouts are on.
- Claude Desktop: check that `"mcpServers"` is at the top level of
  `claude_desktop_config.json`, not inside `"preferences"` or another entry; that the
  `"command"` path is the full path of `xtrkcad-mcp` (`xtrkcad-mcp.exe` on Windows, with
  doubled backslashes); and that you quit the app completely before editing the file and
  started it again after. The app's settings (Developer, or Extensions > Local MCP servers)
  list each server and whether it started.
- Claude Code: `claude mcp list` shows whether `xtrkcad` is connected.

**"List my layouts" finds nothing, or a file isn't found.** Ask the assistant to *check the
XTrkCAD server's setup* (`check_setup`). It shows the layouts folder the server uses and says
if it doesn't exist. The usual causes: `XTRKCAD_PLANS_DIR` not set, so file names are relative
to wherever the app started the server; a typing mistake in the path; or a layout saved
somewhere else. (The server ignores spaces or quotes around the path.) After changing the
settings, restart the assistant.

**"No left and right 'PECO Code 83 #6' turnout ..."** from `generate_track_plan`: the server
didn't find XTrkCAD's parameter files. The message lists where it looked. Set
`XTRKCAD_PARAMS_DIR` to the folder XTrkCAD is installed in (Before you begin, step 3) and
restart the assistant. If it did find them, check the turnout's manufacturer and number in
the track plan against XTrkCAD's turnout list.

**The assistant tells you what to type instead of doing it.** Say so: "use the XTrkCAD tools
to do it". If it still can't, the server isn't connected (above).

**A tool changed a layout that is open in XTrkCAD.** XTrkCAD doesn't notice: close the layout
without saving and open it again. Each tool that changes a layout backs it up first and
names the backup, so an unwanted change can be undone from it.

---

## Appendix A: the tools

You don't need to know the tools to use them: the assistant picks them from what you ask. This
list helps you know what to ask for. The [README](../README.md) describes every tool.

| To... | Ask, for example | Tool |
|---|---|---|
| check the setup | *Check the XTrkCAD server's setup.* | `check_setup` |
| list your layouts | *List my layouts.* | `list_track_plans` |
| check a config | *Check hillside_division.yaml.* | `load_layout_config` |
| make a layout from a config | *Generate the layout from hillside_division.yaml.* | `generate_layout` |
| lay the track plan | *Lay the track plan.* | `generate_track_plan` |
| replace the benchwork of a layout | *Replace the benchwork in my_layout.xtc from my_config.yaml.* | `merge_benchwork` |
| draw the benchwork, with or without track | *Draw a plan view of level 1 with the track.* | `write_plan_view` |
| draw a wall's benchwork heights | *Draw the west wall elevation.* | `write_elevation_view` |
| list the benchwork | *Write a benchwork report.* | `write_benchwork_report` |
| add the standard layers | *Add the standard track layers to my_layout.xtc.* | `add_track_layers` |
| rename layers | *Rename layer "My Yard" to L1-Staging.* | `rename_layers` |
| summarise a layout | *Summarise my_layout.xtc.* | `get_layout_summary`, `write_layout_report` |
| find gaps | *Find the gaps in my_layout.xtc.* | `find_unconnected_endpoints`, `write_gaps_report` |
| see curve radii | *Draw a radius map of my_layout.xtc.* | `get_curve_stats`, `write_radius_map` |
| check rolling stock against the curves | *Which equipment can run on my_layout.xtc?* | `write_equipment_report` |
| measure operating potential | *Write an operation density report.* | `get_operation_density`, `write_operation_density_report` |
| the operating data (Part 2) | *Check my layout's operating data.* | `check_conventions` and the tools in Part 2 |

Each request names the file it is about, or the assistant asks which one; once you've named a
layout it usually keeps to it. File names are in your layouts folder unless you give a full
path.

## Appendix B: the Python API

The tools are also a Python library, for scripts:

```python
from pathlib import Path
from xtrkcad_mcp.config import load_config
from xtrkcad_mcp.generator import generate, default_output_path
from xtrkcad_mcp.svg_views import generate_plan_view, generate_elevation_view

p = Path("hillside_division.yaml")
result = load_config(p)
out = default_output_path(result.config, p)   # hillside_division.xtc
generate(result.config, out)

generate_plan_view(str(p), "hillside_plan_l1.svg", level=1)
generate_elevation_view(str(p), "hillside_elev_west.svg", wall="west")
```

As with the tools, an existing `.xtc` at `out` is backed up first. The MCP tools themselves are
plain functions in `xtrkcad_mcp.server` and take the arguments shown in this guide.
