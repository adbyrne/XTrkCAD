\page track-objects Track Objects and Their Polymorphism

How XTrkCAD, written in C, gives every object on the layout (straight and curved track, turnouts,
structures, drawings, notes, cars, blocks, signals and the rest) a common interface with
type-specific behaviour: a table of function pointers per type, a type index stored in each
object, and a type-specific data block that hangs off a common base. It ends with a checklist for
adding a new object type. The code is in `app/bin/track.h`, `app/bin/trackx.h`, `app/bin/track.c`
and `app/bin/common.h`; each type lives in its own `t*.c` or `c*.c` file.

\tableofcontents

# The pieces {#track-objects-pieces}

C has no classes, so the program builds the three parts of one by hand:

| C++ idea | XTrkCAD | Where |
|---|---|---|
| Base class | `track_t`: the fields every object has | `trackx.h` |
| Derived-class data | `extraData*_t`, which starts with an `extraDataBase_t` | each type's file, `common.h` |
| Virtual function table | `trackCmd_t`: one static table per type | `track.h` |
| Class identity | `TRKTYP_T`: the table's index in the registry | `track.c` (`InitObject()`) |
| Virtual call | a wrapper in `track.c` that indexes the registry by `trk->type` | `track.c` |

## The base object: `track_t` {#track-objects-base}

`track_t` (`trackx.h`) holds what every object has: the link in the layout list (`next`), the
file-stable `index`, the `type`, the layer and scale, the state bits (`TB_*`), the endpoints
(`endCnt`, `endPt`), the bounding box (`lo`, `hi`), the elevation, and a pointer to the
type-specific data (`extraData`, `extraSize` bytes).

Only `track.c` and `cundo.c` include `trackx.h`. Everything else sees `track_p` as an
opaque pointer and uses the accessors in `track.h` (`GetTrkType()`, `GetTrkEndPt()`,
`GetBoundingBox()`, `SetTrkBits()` and the rest).

## The type-specific data: `extraData*_t` {#track-objects-extradata}

Each type declares a struct whose **first member** is an `extraDataBase_t` (`common.h`), which
holds only the type index:

```c
typedef struct extraDataBase_t {
	TRKTYP_T trkType;
} extraDataBase_t;

/* tstraigh.c */
typedef struct extraDataStraight_t {
	extraDataBase_t base;
	coOrd descriptionOff;
} extraDataStraight_t;
```

`NewTrack( index, type, endCnt, extraSize )` (`track.c`) allocates `extraSize` bytes, stores
`type` in both `trk->type` and `trk->extraData->trkType`, links the object into the layout list
and records it for Undo (`UndoNew()`). The type's own code reads its data back with
`GET_EXTRA_DATA()`:

```c
trk = NewTrack( index, T_STRAIGHT, 0, sizeof *xx );
xx = GET_EXTRA_DATA( trk, T_STRAIGHT, extraDataStraight_t );
xx->descriptionOff = savedDescOff;
```

`GET_EXTRA_DATA( TRK, TRKTYP, TYPE )` casts the result of `GetTrkExtraData()` to `TYPE *`. With
`CHECK_EXTRA_DATA` defined, `GetTrkExtraData()` also checks that `trk->type`,
`trk->extraData->trkType` and `TRKTYP` agree. **No build defines `CHECK_EXTRA_DATA`** (checked
2026-12-20 with `grep -rn CHECK_EXTRA_DATA`), so in a normal build the macro is a plain cast: a
wrong type argument is not caught. Define it in a debug build when you change this code.

Passing `T_NOTRACK` as `TRKTYP` skips the type comparison. Code shared between two types that
use the same data struct does this: `compound.c` (turnouts and structures share
`extraDataCompound_t`), `cgroup.c`, and `cbezier.c` (Bezier track and Bezier lines share
`extraDataBezier_t`).

The extra data is resized with `ResizeExtraData()` and freed by `FreeTrack()` after the type's
`deleteTrk` hook has freed whatever it points to.

## The function table: `trackCmd_t` {#track-objects-trackcmd}

`trackCmd_t` (`track.h`) is a struct of a record name and some 35 function pointers. Each type
fills in one static instance, positionally, in the order the struct declares them; `NULL` marks
an operation the type doesn't support. From `tstraigh.c`:

```c
static trackCmd_t straightCmds = {
	"STRAIGHT",
	DrawStraight,
	DistanceStraight,
	DescribeStraight,
	DeleteStraight,
	WriteStraight,
	ReadStraight,
	MoveStraight,
	...
	NULL,			/* redraw */
	...
	CompareStraight
};
```

Because the initializer is positional, a new member must be added at the **end** of `trackCmd_t`;
anywhere else shifts every following entry in every table. Comment the `NULL` entries with the
slot name, as above, so a reader can tell them apart. Trailing members can be left out: C sets
them to `NULL`.

The slots, by group:

| Group | Slots |
|---|---|
| Identity and file I/O | `name`, `read`, `write`, `audit`, `compare` |
| Drawing | `draw`, `redraw`, `drawDesc`, `drawPositionIndicator`, `advancePositionIndicator` |
| Geometry and picking | `distance`, `getAngle`, `getLength`, `getTrackParams`, `describe` |
| Editing | `move`, `rotate`, `rescale`, `flip`, `split`, `trim`, `merge`, `moveEndPt`, `modify`, `makeParallel`, `ungroup`, `rebuildSegs` |
| Train running | `traverse`, `checkTraverse`, `activate` |
| Capabilities | `query` |
| Lifetime and Undo | `deleteTrk`, `storeData`, `replayData`, `releaseData`, `keepData` |
| Reports | `enumerate` (parts list) |

`drawDesc` is declared but no code in `track.c` calls it (2026-12-20); every table sets it to
`NULL`.

# Registration {#track-objects-registration}

`InitObject( trackCmd_t * )` (`track.c`) appends the table to the registry, a `dynArr_t` of
pointers (`trackCmds_da`), and returns its index. The index *is* the type: each type keeps it in
a file-level `TRKTYP_T` variable, initialised to `-1`:

```c
static TRKTYP_T T_STRAIGHT = -1;	/* EXPORT and declared in a header if other files test it */

void InitTrkStraight( void )
{
	T_STRAIGHT = InitObject( &straightCmds );
	log_straight = LogFindIndex( "straight" );
}
```

The order at startup (`misc.c`, the main initialisation):

1. `InitTrkTrack()` registers `notrackCmds` first, so `T_NOTRACK` is index 0. Every entry of that
   table that is set calls `AbortNoTrack()`, which fails a `CHECKMSG()`. Code that loops over the
   registry starts at index 1 to skip it.
2. `CreateMenus()` registers the types whose init function also builds a menu entry:
   `InitTrkNote()` (`T_NOTE`) and `InitCmdTrain()` (`T_CAR`).
3. `Initialize()` (`custom.c`) registers the rest: curve, Bezier and Bezier line, straight,
   easement, Cornu, turnout, turntable, structure, draw, then the layout-control objects (block,
   switch motor, signal, control, sensor).

Indexes are only valid for the session. They are never written to a file (the record name is),
and they change if the registration order changes, so don't store or compare them against
literals. Before its init function runs, a type's variable is `-1`, the same value as an
unregistered `T_NOTRACK`; nothing may create or test objects of that type before then.

The types registered on 2026-12-20, with their record names:

| Variable | Record name | File |
|---|---|---|
| `T_NOTRACK` | `NOTRACK` | `track.c` |
| `T_STRAIGHT` | `STRAIGHT` | `tstraigh.c` |
| `T_CURVE` | `CURVE` | `tcurve.c` |
| `T_EASEMENT` | `JOINT` | `tease.c` |
| `T_BEZIER`, `T_BZRLIN` | `BEZIER`, `BZRLIN` | `tbezier.c` |
| `T_CORNU` | `CORNU` | `tcornu.c` |
| `T_TURNOUT` | `TURNOUT ` | `cturnout.c` |
| `T_STRUCTURE` | `STRUCTURE` | `cstruct.c` |
| `T_TURNTABLE` | `TURNTABLE` | `cturntbl.c` |
| `T_DRAW` | `DRAW` | `cdraw.c` |
| `T_NOTE` | `NOTE` | `trknote.c` |
| `T_CAR` | `CAR ` | `ctrain.c` |
| `T_BLOCK` | `BLOCK` | `cblock.c` |
| `T_SWITCHMOTOR` | `SWITCHMOTOR` | `cswitchmotor.c` |
| `T_SIGNAL` | `SIGNAL` | `csignal.c` |
| `T_CONTROL` | `CONTROL` | `ccontrol.c` |
| `T_SENSOR` | `SENSOR` | `csensor.c` |

To get the current list: `grep -n "= InitObject" app/bin/*.c`.

# Dispatch {#track-objects-dispatch}

The registry is `static` in `track.c`, so the rest of the program never touches a `trackCmd_t`
directly. It calls a wrapper, and the wrapper looks up the table by the object's type:

```c
#define trackCmds(N) DYNARR_N( trackCmd_t*, trackCmds_da, N )

EXPORT void MoveTrack( track_p trk, coOrd orig )
{
	...
	trackCmds( trk->type )->move( trk, orig );
}
```

The wrapper is where an optional slot gets its default. Mandatory slots are called without a
check; a `NULL` there crashes. Optional slots are tested first, and what the wrapper does without
one differs:

| Behaviour without the slot | Slots (wrapper) |
|---|---|
| Mandatory: called unchecked | `draw` (`DrawTrack()`), `distance` (`GetTrkDistance()`, `OnTrack()`), `describe` (`DescribeTrack()`), `deleteTrk` (`FreeTrack()`), `write` (`WriteTracks()`), `read` (`ReadTrack()`), `move` (`MoveTrack()`) |
| Silently skipped, or returns `FALSE` | `query` (`QueryTrack()` returns `FALSE`), `rotate`, `rescale`, `ungroup`, `flip`, `activate`, `enumerate`, `audit`, `rebuildSegs`, `storeData`, `replayData` |
| Common part only | `compare` (`CompareTrack()` compares type, index, layer, scale and endpoints, then calls the hook if there is one) |
| Returns "can't" to the caller | `modify` (`ModifyTrack()` returns `C_TERMINATE`), `split` (`SplitTrack()`) |
| Tells the user | `getAngle` (`GetAngleAtPoint()`: `MSG_GAAP_BAD_TYPE`), `moveEndPt` (`MoveEndPt()`: `MSG_MEP_INV_TRK`) |
| Logic error | `getTrackParams` (`GetTrackParams()`: `CHECK( FALSE )`) |

`releaseData` and `keepData` are only used as a pair: `OwnsTrackData()` is true when a type has
both. See *Who owns a track's arrays under Undo* in \ref code-quality-safe-conventions
"Confirmed-safe codebase conventions" for what the four Undo hooks do.

Read the wrapper before relying on a default: the table above is a summary as of 2026-12-20, and
some wrappers do more than dispatch. `RotateTrack()` and `RescaleTrack()` move the endpoints
themselves before calling the hook, so the hook only updates the extra data (and an object
without the hook doesn't move at all); `ModifyTrack()` clears the elevation first;
`SplitTrack()` handles non-track objects separately.

## Reading: dispatch by record name {#track-objects-read}

Reading a layout has no object yet, so `ReadTrack()` dispatches on the line instead: it compares
the start of the line with each table's `name` (`strncmp( line, name, strlen( name ) )`), in
registration order, and calls the first match's `read`. `TABLEEDGE` and `TEXT` lines are handled
before the loop; they create other types' objects. (A binary search over a sorted copy exists
behind `bsearchRead`, which is `0`.)

Because the match is on a prefix, a record name that is the start of another keyword would take
that keyword's lines too. `CAR ` and `TURNOUT ` end in a space to rule that out; a new name must
not be a prefix of any other line keyword in a layout file.

`read` parses the line with `GetArgs()` (see \ref getargs-extensibility "GetArgs() extensibility"),
reads the segment and endpoint lines that follow (`ReadSegs()` into an array of its own, or
`ReadSegsEndPts()` if it keeps only the end points), and creates the object with `NewTrack()`.
`write` writes the same record. `ReadTrack()`'s callers are `fileio.c` (layout files), `macro.c`
(demo playback) and `track.c` (reading the expected tracks in a regression check).

## Capabilities instead of type tests: `query` {#track-objects-query}

The `query` slot answers yes/no questions about an object: `QueryTrack( trk, Q_* )`, with the
`Q_*` constants in `track.h` (`Q_ISTRACK`, `Q_CAN_PARALLEL`, `Q_CAN_GROUP`, `Q_MODIFY_CAN_SPLIT`,
`Q_IS_TURNOUT`, …). Each type answers with a `switch` that returns `TRUE` for what it supports:

```c
static BOOL_T QueryStraight( track_p trk, int query )
{
	switch ( query ) {
	case Q_CAN_PARALLEL:
	case Q_CAN_MODIFYRADIUS:
	case Q_CAN_GROUP:
	case Q_ISTRACK:
	...
		return TRUE;
	default:
		return FALSE;
	}
}
```

`IsTrack()` is `QueryTrack( trk, Q_ISTRACK )`: true for objects trains run on, false for
drawings, notes, structures, cars and the layout-control objects.

Prefer a `Q_*` capability to a type test (`GetTrkType( trk ) == T_TURNOUT`) in new code: a new
type then joins in by answering the query, without a change at every call site. Both styles are in
use (about 170 `QueryTrack()` calls with a `Q_*` constant and 120 direct type comparisons in
`app/bin`, 2026-12-20). A direct test is still right where the behaviour belongs to one type only.
A new `Q_*` constant takes the next free number; say in a comment which types answer `TRUE`.

# A second level: segments {#track-objects-segments}

Many types (turnouts, structures, Bezier and Cornu track, drawings) are made of `trkSeg_t`
segments, and those have their own, simpler dispatch: a `switch` on the segment's `type`
character (`SEG_*`, `trkseg.h`), not a table. `SegProc()` (`trkseg.c`) sends a `segProc_e`
command (get length, split, traverse, get angle, …) to `StraightSegProc()`, `CurveSegProc()`,
`JointSegProc()` or `BezierSegProc()`; drawing, reading and writing segments (`DrawSegs()`,
`ReadSegs()`, `WriteSegs()`) switch on the type the same way. A type's `trackCmd_t` hooks often
just loop over its segments and call these. `trkseg.h` says which union member of `trkSeg_t`
each `SEG_*` uses.

## Who owns a segment's memory {#track-objects-segment-ownership}

A `trkSeg_t` can point to memory: the points of a polygon (`u.p.pts`), the string of a text
(`u.t.string`), and the arcs of a Bezier segment (`bezSegs`), which are worked out from its four
control points. A byte copy of a segment copies these pointers, not what they point to, so every
array of segments has to say who frees what (\devissue{114}).

1. **Derived data.** `bezSegs` and a Cornu track's `arcSegs` are a cache. They can always be
   rebuilt from the definition: the control points (`FixUpBezierSeg()`), or the Cornu's end
   positions, angles, radii and centres (`FixUpCornu0()`).
2. **One owner.** Each non-empty `bezSegs` belongs to exactly one segment in exactly one owning
   array. Owning arrays are a track's extra data (`arcSegs`), a compound's `segs`, a turnout or
   structure definition's `segs`, and a command's private scratch array (`Da.crvSegs_da` in the
   Cornu editor, `parallelCornu_da` in `tcornu.c`). Static arrays such as the hot bar's are views
   and are never freed.
3. **Slots.** A slot past `max` is zero: `MyRealloc()` always allocates a new, zeroed block and
   moves the array, so no pointer into a dynamic array survives an append. A slot between `cnt` and
   `max` still holds what it held before `DYNARR_RESET`. Before an owning array is emptied, what
   its slots own is freed (`FreeCornuSegs()`, `FreeFilledDraw()`).
4. **Copying.** A byte copy of segments is finished only when `CloneFilledDraw()` has run on it:
   it copies points and text, clears `bezSegs` and rebuilds the arcs. `CopyPoly()` copies points
   and text but leaves `bezSegs` shared; the definition constructors (`CreateNewTurnout()`,
   `CreateNewStructure()`) clear `bezSegs` themselves before they rebuild. A copy that is moved or
   rotated (`MoveSegs()`, `RotateSegs()`, `FlipSegs()` rebuild the arcs in place) is detached first
   with `DYNARR_INIT( trkSeg_t, seg.bezSegs )`.
5. **Undo.** Undo never stores derived data. Compounds store copies of their definition, title,
   paths and pier name (`StoreCompound()`, `ReplayCompound()` rebuilds the arcs). Bezier and Cornu tracks store none:
   `keepData` puts the live arrays back after a snapshot is read, and `rebuildSegs` regenerates them
   (\ref track-objects-trackcmd "trackCmd_t", \devissue{110}).
6. **Freeing.** Owned members are freed by segment type, and only where the memory really goes:
   `deleteTrk` (called from `FreeTrack()`), `releaseData`, or when an old array is replaced.
   `FreeFilledDraw()` frees all three (points, text and arcs) and is the counterpart of
   `CloneFilledDraw()`: compounds, definitions, draws and cars all use it (\devissue{131}).
   `EmptyDefinition()` (`compound.c`) frees the segments of a deleted turnout or structure
   definition. The definition stays in its list with `segCnt` 0, as the hot bar and Refresh keep
   pointers to it, so code that walks the list has to skip it.
7. **Producers borrow.** `ConvertToArcs()` and the Cornu Bezier context (`CallCornu0()`,
   `new_bezctx_xtrkcad()`) fill an array that its owner has emptied. They never free it.
   `new_bezctx_xtrkcad()` takes only an array without storage: the owner frees it first
   (`FreeCornuSegs()`). An array that still holds storage fails a `CHECK` and aborts the program.
8. **The preview owns nothing.** `tempSegs_da` is only the preview of the active tool, so a plain
   `DYNARR_RESET` empties it (\devissue{132}). A preview that needs points borrows them from a buffer
   of the tool (`boxPts` in `drawgeom.c`, `parallelPts_da` in `cdraw.c`), and one with Bezier or
   Cornu curves builds them in a private array and copies only plain lines and arcs
   (`MakeParallelBezier()`, `MakeParallelCornu()`). Size the array with `DYNARR_SET` before writing to
   a slot: nothing else gives it room. It is not for a dialog's data either: a dialog can stay open
   while another tool runs, and that tool's preview would replace it.
9. **Reading.** `ReadSegs()` fills an array of the caller's, which has to be empty and without
   storage, as a reused slot would still hold the pointers of its last segment. The caller frees it
   with `CleanSegs()`, or takes the segments over and frees only the array (`ReadDraw()`). If a line
   can't be read, `ReadSegs()` frees what it has read.
10. **Capturing.** `tempSegDrawFuncs` and `DC_SEGTRACK` draw an object as segments, into the array
    `segs_p` of the `drawCmd_t` (`CaptureSeg()`). That array owns the points and text; the car dialog's
    Import, Group, and the preview of Move and Rotate each have their own, freed with `CleanSegs()`.

To check a change against the rules: run the `*leak` ParamCheck tests (\ref regression-tests) on
the AddressSanitizer build. A use-after-free means a pointer was freed while another array still
shared it; `MEMCHECK` growth means an array was emptied without releasing its slots.

# Adding a new object type {#track-objects-new-type}

1. **Data.** Declare `extraData<Name>_t` with `extraDataBase_t base;` as its first member. If
   other files need it, put it in a header (as `tbezier.h`, `tcornu.h` and `compound.h` do);
   otherwise keep it in the `.c` file.
2. **Type variable.** `static TRKTYP_T T_<NAME> = -1;` (or `EXPORT` plus an `extern` in
   `track.h` or the type's header if other files must test it).
3. **Hooks.** Write at least the mandatory ones (`draw`, `distance`, `describe`, `deleteTrk`,
   `write`, `read`, `move`) and a `query`. `deleteTrk` frees everything the extra data points to,
   but not the extra data itself.
4. **Table.** `static trackCmd_t <name>Cmds = { "<NAME>", ... };`, positional, with `NULL`s
   commented. Pick a record name that is not a prefix of another keyword
   (\ref track-objects-read "Reading").
5. **Register.** `T_<NAME> = InitObject( &<name>Cmds );` in an `InitTrk<Name>()` function, called
   from `Initialize()` in `custom.c` (or from `CreateMenus()` if it builds a menu entry).
6. **Create.** Make objects with `NewTrack( 0, T_<NAME>, endCnt, sizeof( extraData<Name>_t ) )`
   (index 0 takes the next free one) and set up the extra data and endpoints after it.
7. **Undo.** If the extra data points to arrays or strings the object frees or replaces, add
   `storeData`, `replayData`, `releaseData` and `keepData` (\devissue{110}, \devissue{122}).
   A type whose segments are derived data, as Bezier and Cornu are, keeps the live arrays
   instead of copying them (\ref track-objects-segment-ownership "Who owns a segment's memory").
8. **Test.** A unit test in `app/bin/unittest/` for the geometry, and a save/reload round trip:
   `write` and `read` must agree, and `compare`, if you add one, is what the regression tests use
   to check a replayed layout against the expected one.
