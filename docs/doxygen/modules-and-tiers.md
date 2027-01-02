\page modules-and-tiers Modules and Dependencies

How the files of the application group into modules, how the modules depend on each other, and
where the dependencies run against the expected direction. Read it to find out which part of the
program a file belongs to, and whether a call you come across is normal or an exception.

`app/bin` is mostly one flat directory. The modules below are a way of reading it, not something
the build or the directory layout enforces. The levels they are arranged in are called **tiers**
here, because "layer" already means a drawing layer in XTrkCAD.

The counts on this page were measured on 2026-12-18 (\ref modules-method "How it was measured").
They show proportions; they are not kept up to date.

\tableofcontents

# Overview {#modules-overview}

1. The roughly 100,000 lines of code of the application split into **18 modules** in **5 tiers**
   (services, model, object types, features, control) above the UI library `wlib`.
2. Formally, everything depends on everything: the 18 modules form a single dependency cycle.
   In practice the system is well tiered. Only **777 of 9,848** references that cross a module
   boundary (7.9%) point upward, or 4.4% if the cross-cutting services are counted as well.
3. **Seven patterns** explain 99.6% of these upward references
   (\ref modules-patterns "The patterns behind the upward references"). If you know them, you can
   read the system as a tiered model and know where the exceptions are.
4. Apart from the parts list store, `app/bin` doesn't use GTK directly. In the other direction,
   `wlib` calls back into the application in several places (\ref modules-wlib "The boundary to wlib").
5. The central hubs are `track.c`, `utility.c`, `misc.c`, `draw.c` and `menu.c`. `menu.c` alone
   uses 77 other files: this is where the application is assembled.

\image html modules-and-tiers.svg "Modules and tiers" width=100%

Grey arrows are downward references (150 or more), red arrows upward references (20 or more). The
numbers are reference counts. <a href="modules-and-tiers.svg">Open the diagram on its own</a> to
read the small print.

# The modules {#modules-list}

Code is the number of lines in the `.c` files without comments and blank lines. The modules in
italics are libraries and are not among the 18.

| Tier | Module | Files | Code | Contents (examples) |
|:---|:---|---:|---:|:---|
| 5 Control | **Application framework** | 15 | 5,475 | `misc.c` (`wMain()`, messages), `custom.c`, `command.c`, `menu.c`, `appmainwindow/`, preference dialogs |
| 5 Control | **Macros** | 1 | 2,769 | `macro.c`: recording and playback, demos, regression tests |
| 4 Features | **Editing commands** | 16 | 15,941 | `cselect`, `cstraigh`, `ccurve`, `cbezier`, `ccornu`, `cjoin`, `csplit`, `cmodify`, `cpull`, `cparalle`, `celev`, `cprofile`, `cruler`, `csnap`, `cdescribe`, `dease` |
| 4 Features | **Files and parameters** | 14 | 6,346 | `fileio`, `paramfile*`, `dprmfile`, `partcatalog`, `archive`, `manifest`, `savefile`, `paths`, `directory` |
| 4 Features | **Import, export, print** | 8 | 3,385 | `dxf*`, `svg*`, `cprint`, `dbitmap`, `dprintexportfilter` |
| 4 Features | **Reports and parts lists** | 7 | 3,824 | `reports*`, `dreportsfilter`, `denum`, `parts/` |
| 3 Object types | **Track types** | 6 | 8,375 | `tstraigh`, `tcurve`, `tease`, `tbezier`, `tcornu`, `cturntbl` |
| 3 Object types | **Compound** | 8 | 12,320 | `compound`, `cturnout`, `cstruct`, `turnout`, `dcmpnd`, `ctodesgn`, `chndldto`, `cgroup` |
| 3 Object types | **Drawing objects** | 4 | 6,687 | `cdraw`, `drawgeom`, `ctext`, `dbench` |
| 3 Object types | **Control objects** | 6 | 3,591 | `cblock`, `csignal`, `csensor`, `cswitchmotor`, `ccontrol`, `dcontmgm` |
| 3 Object types | **Notes** | 9 | 2,462 | `trknote`, `cnote`, `*noteui`, `jsonnoteerror`, `notenames`, `dmanagenotesui` |
| 3 Object types | **Cars and trains** | 12 | 8,584 | `ctrain`, `cars/` |
| 3 Object types | *cornu* | 4 | 1,257 | `app/cornu/`: Spiro and `bezctx_xtrkcad.c` |
| 2 Model | **Track model** | 7 | 8,074 | `track`, `trkendpt`, `trkseg`, `elev`, `elevjoin`, `scale`, `layout` |
| 2 Model | **Layers** (drawing layers) | 4 | 2,771 | `dlayer`, `dlayergroup*`, `dselectlayers` |
| 2 Model | **Undo/redo** | 2 | 1,132 | `cundo`, `undostream` |
| 1 Services | **Drawing and view** | 4 | 3,183 | `draw`, `ddrawprim`, `drawruler`, `mapwindow` |
| 1 Services | **Dialog framework** | 11 | 2,372 | `form/` |
| 1 Services | **Base services** | 12 | 1,425 | `utility`, `getargs`, `filelines`, `mymalloc`, `lprintf`, `i18n`, `locale`, string helpers |
| 1 Services | *dynstring, cJSON* | 2 | 2,481 | `app/dynstring/`, `app/cJSON/` |
| 0 | *wlib* | | about 11,000 | GTK 3 abstraction, contains `main()` |

The `c`/`d`/`t` file prefixes (\ref source-naming-convention "Source naming convention") say
little about the module. `dease.c` is in effect part of the track types, `draw.c` is not a dialog,
and `cselect.c` holds model state.

# The dependencies in numbers {#modules-numbers}

| | References |
|:---|---:|
| Crossing a module boundary, total | 17,562 |
| of these, to cross-cutting services | 7,714 |
| remaining | 9,848 |
| of these, **upward** (against the tiering) | **777 (7.9%)** |
| of these, within the same tier | 408 |

The strongest downward dependencies:

| From | To | References | Why |
|:---|:---|---:|:---|
| Editing commands | Track model | 1,443 | commands create and modify tracks |
| Track types | Track model | 1,254 | the types implement the base object |
| Compound | Track model | 1,140 | the types implement the base object |
| Editing commands | Drawing and view | 599 | commands draw temporary geometry |
| Cars and trains | Track model | 315 | a car on the layout is a track object too (`T_CAR`) |
| Cars and trains | Dialog framework | 190 | many dialogs |
| Track model | Drawing and view | 164 | the model draws itself (`mainD`, `MainRedraw()`) |

# The patterns behind the upward references {#modules-patterns}

| # | Pattern | References | Share |
|:---|:---|---:|---:|
| P1 | Registration with menus, command management and info bar | 323 | 41.6% |
| P2 | Object types use code from command files | 136 | 17.5% |
| P3 | The selection state lives in `cselect.c` | 55 | 7.1% |
| P4 | The parameter catalogue and file paths live in the files module | 101 | 13.0% |
| P5 | Macro and regression hooks | 32 | 4.1% |
| P6 | The model knows concrete types | 72 | 9.3% |
| P7 | The drawing code (`draw.c`) also dispatches input | 55 | 7.1% |
| | other | 3 | 0.4% |

## P1: Registration with menus, commands and info bar {#modules-p1}

Commands and object types call `AddMenuButton()`, `MenuRegister()`, `InfoDefaultControls()`,
`InfoSetControls()`, `DoCommandB()` and `Reset()`, and read `angleSystem`. Conversely,
`CreateMenus()` in `menu.c` calls nearly every `InitCmd*` function.

The application framework is two things at once: a registration API, which belongs low down, and
the place where the application is assembled, which belongs at the top. That is where the cycle
comes from. It is a common arrangement, not a defect. When reading the code, think of `menu.c`,
`command.c` and `infobar.c` as a service, and of only `CreateMenus()` and `wMain()` as the top.

## P2: Object types use code from command files {#modules-p2}

- `tease.c` and `tcurve.c` read the easement settings (`easeR`, `easeL`) from `dease.c`, the
  easement dialog.
- `tcornu.c` calls `CallCornu0()`, `CornuMinRadius()` and others in `ccornu.c`.
- `tbezier.c` calls `ConvertToArcs()` and `BezierLength()` in `cbezier.c`.
- `drawgeom.c` uses `DrawArrowHeads()` from `ccurve.c`.
- Many types call `DoDescribe()` (`cdescribe.c`) and `SnapPos()` (`csnap.c`).

The geometry math for Bezier and Cornu is in the command files, not in the type files. To work on
the memory management of these types, read `cbezier.c` and `ccornu.c` as well.

## P3: The selection state lives in a command file {#modules-p3}

`track.c`, `scale.c`, `fileio.c`, `cundo.c`, `dlayer.c`, `cturnout.c`, `cstruct.c` and `ctrain.c`
use `selectedTrackCount`, `SelectRecount()`, `SetAllTrackSelect()`, `GetSelectedBounds()` or
`DeselectLayer()`. The selection is part of the model (each object has a `TB_SELECTED` bit), but a
command file manages it. `cselect.c` is the largest file in `app/bin` by lines of code, and 12
modules use it.

## P4: The parameter catalogue lives in the files module {#modules-p4}

- The compound and car files call `IsParamValid()`, `PutTitle()`, `AddParam()` and `OpenCustom()`
  and read `curParamFileIndex` (`paramfile.c`, `paramfilelist.c`, `fileio.c`).
- The parser (`getargs.c`, `filelines.c`) reads `paramFile` and `paramLineNum` from `fileio.c`.

The catalogue (which turnouts and cars exist, and from which parameter file) is really model
knowledge, but the files module manages it. Its lifetime matters, because a parameter file can be
unloaded while the layout uses its parts: see
\ref track-objects-segment-ownership "Who owns a segment's memory".

## P5: Macro and regression hooks {#modules-p5}

`ctrain.c`, `dlayer.c`, `cselect.c` and others call `AddPlaybackProc()`. `fileio.c` calls
`RegressionSnapshotCompare()` and `RegressionSnapshotWrite()`, and `form/` calls `RecordPrintf()`.
The commands also use `MyGetKeyState()` from `macro.c` 71 times, which is counted as cross-cutting.
Recording and playback are wired throughout the application, and the
\ref regression-tests "regression tests" rely on that.

## P6: The model knows concrete types {#modules-p6}

- `track.c` reads `T_TURNOUT` and calls `UncoupleCars()`, `CheckDeleteBlock()` and
  `CheckDeleteSwitchmotor()`.
- `trkseg.c` calls `FixUpBezierSeg()`, `StraightSegProc()` and `CurveSegProc()`.
- `cundo.c` calls `AttachTrains()`, `UpdateBlockEnds()` and `UpdateSwitchMotorBoxes()`.

These calls bypass the function table (\ref track-objects "Track Objects and Their Polymorphism"),
so the model is not fully type-neutral. `trkseg.c` in particular is closely tied to the track types
(\ref track-objects-segments "A second level: segments").

## P7: The drawing code also dispatches input {#modules-p7}

`draw.c` calls `DoCurCommand()`, `DoCommandB()`, `InfoPos()`, `InfoScale()`, `PlaybackMouse()`,
`EditCut()`, `EditCopy()` and `EditPaste()`. It does not only draw: it also passes mouse and
keyboard input to the current command (`DoMouse()`). Logically that part belongs to the
application framework.

# Hubs {#modules-hubs}

The files that most other modules use:

| File | Module | Used by modules | References |
|:---|:---|---:|---:|
| `mymalloc.c` | Base services | 18 | 1,103 |
| `misc.c` | Application framework | 17 | 1,900 |
| `lprintf.c` | Base services | 17 | 1,101 |
| `utility.c` | Base services | 16 | 2,753 |
| `draw.c` | Drawing and view | 16 | 1,310 |
| `track.c` | Track model | 15 | **3,382** |
| `form/dialog.c` | Dialog framework | 15 | 154 |
| `layout.c` | Track model | 14 | 255 |
| `cundo.c` | Undo/redo | 12 | 299 |
| `cselect.c` | Editing commands | 12 | 132 |

The files that use the most other files: `menu.c` 77, `fileio.c` 43, `cstruct.c`, `cturnout.c` and
`track.c` 40 each, `cselect.c` 34.

146 global variables are used outside the file that defines them. The most widespread are `mainD`
(the drawing area, 16 modules), `zero` (12), `paramVersion` (11), `tempD` (11), `mapD` (10),
`units` (10) and `selectedTrackCount` (8).

`misc.c` is in the list because it holds both `wMain()`, the top of the application, and basics
such as `zero`, `units`, `AbortProg()`, `NoticeMessage()`, `ErrorMessage()` and `InfoMessage()`.
`app/bin/CMakeLists.txt` also lists it twice, in `xtrkcad-lib` and in the executable.

# The boundary to wlib {#modules-wlib}

Application code goes through the `wlib` API (\ref wlib-interaction "wlib interaction"). The one
exception is the parts list store: `parts/partstore.c` keeps its data in a `GtkListStore` and
includes the GTK headers through `parts/partsprivate.h`.

Every module uses the `wlib` API, the track model included (74 times, for example `wGetTimer()`,
`wPrefSetFloat()`, `wStandardFont()` and `wFilSelCreate()`). So the model is not free of UI code:
its dialogs are built in.

`wlib` also calls back into the application, so it can't be linked on its own. Its unit tests and
`test_drawcairo` define stubs for what they need.

| wlib file | Calls | Defined in |
|:---|:---|:---|
| `main.c` | `wMain()`, `wPrintVersion()` | `misc.c` |
| `bitmap.c`, `print.c` | `wPrefGetFloat()` | `appdefaults.c`, which adds the application's defaults; `wlib` itself has only `wPrefGetFloatBasic()` |
| `drawcairo.c` | `GetLBorder()`, `GetBBorder()` | `draw.c` (declared locally in `drawcairo.c`) |
| `help.c` | `GetCurCommandName()` | `command.c` |
| `osxhelp.c` | `CheckHelpTopicExists()` | `misc.c` (`osxhelp.c` has a weak fallback) |

# In which order to read the source {#modules-reading-order}

1. **The model**: `track.h`, `trackx.h`, `track.c` and `trkseg.h`, for the objects, the track list
   and the function table. \ref track-objects "Track Objects and Their Polymorphism" explains them.
2. **One simple type from end to end**: `tstraigh.c` (the type) and `cstraigh.c` (the command).
   They show how a command creates a track and how the function table then takes over.
3. **Undo**: `cundo.c`, because it touches every type.
4. **How commands run**: `DoCurCommand()` in `command.c`, `DoMouse()` in `draw.c` and
   `CreateMenus()` in `menu.c`.
5. **Other modules as needed**. For the memory of Bezier, Cornu and compound objects, read
   `tbezier.c` with `cbezier.c`, `tcornu.c` with `ccornu.c`, and `compound.c` with `cturnout.c` and
   `paramfile.c`.

While reading, ask which tier you are in, and whether the call in front of you is one of the seven
patterns. If it is not, it either points downward, which is normal, or it is a real anomaly.

# How it was measured {#modules-method}

- All 152 `.c` files of the application and its libraries were parsed with libclang on 2026-12-18.
  The `wlib` code was not parsed, and generated headers were replaced by stubs.
- This gave 1,536 exported functions and 196 global variables, and for each file its direct calls,
  its function references without a call (callbacks, function tables) and its accesses to global
  variables. A *reference* is one such use across a file boundary. Every site counts.
- **Cross-cutting services** are memory, logging, messages and `AbortProg()`, geometry helpers,
  `zero`, `units`, formatting, preferences, icons and the product name. Nearly every module uses
  them, so they say nothing about the tiers and are counted separately.
- Calls through the track function table and through other function pointers can't be attributed to
  a target this way and are not counted. They are intended polymorphism and point downward.
- `archive.c`, the two `svg*.c` files, `ctodesgn.c` and `parts/partstore.c` each had a parse error
  because a third-party header was missing, so their references may be incomplete.

The diagram is `docs/doxygen/images/architecture/modules-and-tiers.svg`, made with Graphviz from
the same measurement. Its `.dot` source is not in the repository.
