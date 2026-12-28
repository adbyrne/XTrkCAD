\page playback-commands Playback Command Reference

Every command a playback script can use: the demos in `app/lib/demos/`, the recordings that
Macro > Record makes, and the regression scripts in `app/bin/unittest/testfiles/`. Read it when
you write or fix a regression script. What each regression test covers is in
\ref advanced-optional-local-checks "Regression tests and other local checks" on the
\ref testing "Testing" page, and the demos are on
\ref regression-tests "Regression Test Demos".

\tableofcontents

# How a script is read {#playback-reading}

`Playback()` (`macro.c`) reads a script a line at a time:

1. An empty line, or one starting with `#`, is skipped.
2. A line that is a layout record (a track, a draw, a car, a layer...) is read as a layout file
   would read it (`ReadTrack()`), so a script can build a layout without the mouse.
3. The commands built into `Playback()` come next: the first table below.
4. Anything else is looked up among the commands that other files register with
   `AddPlaybackProc()`: the other tables. A line that matches none of them shows
   `MSG_PLAYBACK_UNK_CMD`.

A new command is added with `AddPlaybackProc("NAME", proc, NULL)`, usually in the init function
of the file that implements it. The label is compared with the start of the line, so `proc` gets
the rest of the line with the leading spaces removed. Add it to this page too.

Most commands are written by Macro > Record and replayed as they are; the regression test
`RegressionParamCheck.record` checks that playback reads each kind of dialog field as recording
writes it. The checks (`PARAMCHECK`, `VIEWCHECK`, `MAPCHECK`, `MEMCHECK`, `REGRESSION START`) are
written by hand.
Under `-T` (the regression tests), a failed check logs `FAIL` and counts as a regression failure;
in an interactive playback it goes to `error.log` in the work directory.

# Script flow and display {#playback-flow}

Built into `Playback()` (`macro.c`).

| Command | What it does |
|:---|:---|
| `VERSION <n>` | The script's format version. A script newer than the program, or older than it still reads, stops with a notice. |
| `DEMOINIT` | Resets the settings a demo depends on to their defaults (`DemoInitValues()`). |
| `MESSAGE` ... `END` | Shows the lines between them in the demo window. A `STEP` among them pauses there. |
| `CLEAR` | Clears the demo window's text. |
| `STEP` | Pauses until the user presses Next. Under `-T`, and in Play All, playback goes on. |
| `PAUSE <ms>` | Waits, scaled by the playback speed. More than 10000 ms is taken as 1000. |
| `BIGPAUSE <ms>` | A longer wait, at least the drag timeout. |
| `TIMESTART`, `TIMEEND` | Time the commands between them, with no pauses, and show the time. |
| `ROOMSIZE <x> <y>` | Sets the room size. |
| `SCALE <scale>` | Sets the layout scale, e.g. `SCALE HO`. |
| `ORIG <zoom> <x> <y>` | Sets the main window's zoom and origin; zoom `0` fits the layout. |
| `REDRAW` | Resolves connections, recomputes elevations and redraws. A script that reads connections, such as a report, needs one after its tracks. |
| `RESET` | Presses Esc: ends the current command. |
| `MEMSTATS` | Shows memory statistics in the demo window. |
| `SNAPSHOT [<dpi> <scale> <x> <y> <w> <h>]` | Saves a picture of the layout, when the playback was started to document it. |
| `DOCUMENT ON`, `DOCUMENT OFF`, `DOCUMENT COPY` ... `END` | Turn copying to the documentation file on and off, and copy the lines up to `END` into it. |

# Mouse, keys, menus and commands {#playback-input}

| Command | Where | What it does |
|:---|:---|:---|
| `MOUSE <action> <x> <y>` | `draw.c` | A mouse action at a layout position. `<action>` is a `wAction` code (`wlib.h`): 1 move, 2/3/4 left down/drag/up, 5/6/7 right down/drag/up, 12 double click. A key is `8 + (key << 8)`: `MOUSE 8200` is the space key, which ends a placement, and `MOUSE 3336` Enter. |
| `KEY <key> <x> <y>` | `draw.c` | A key press at a layout position. |
| `KEYSTATE <n>` or `KEYSTATE SCA` | `macro.c` | The modifier keys held for the next mouse actions: a number, or any of `S` (Shift), `C` (Ctrl) and `A` (Alt). |
| `COMMAND <name>` | `command.c` | Starts a command by its help key without `cmd`, e.g. `COMMAND Straight` for `cmdStraight`. `COMMAND Undo` and `COMMAND Redo` undo and redo. |
| `MENU <x> <y> "<menu>" "<item>"` | `menu.c` | Picks an item from a pop-up menu. |
| `HOTBARSELECT <title>` | `chotbar.c` | Selects the hot bar object with that full title. If none matches, the test fails. |
| `MOVEMODE <n>` | `cselect.c` | Sets Move and Rotate's mode, 0 to 3; adding 16 turns off drawing while moving. |
| `CTURNOUT DESIGNER SHOW <design>` | `ctodesgn.c` | Opens the Turnout Designer for a design, named as on its menu. |

# Dialogs {#playback-dialogs}

The details, with the special values for lists, text fields and buttons, are under "Dialog values
(`RegressionParamCheck.*`)" in \ref advanced-optional-local-checks "Regression tests and other local checks".

| Command | What it does |
|:---|:---|
| `PARAMETER <dialog> <field> <value>` | Sets a field of an open dialog, as the user would. `PARAMETER <dialog> <list> <n>` picks row `<n>` of a list, `... ALL` selects every row, `... FOCUSOUT` plays back a combo box's entry losing focus. |
| `PARAMCHECK <dialog> <field> <value>` | Checks a field's value. For a message field `<value>` is `shown` or `hidden`; for a button, `ok` or `cancel`, `active` or `inactive`; for a colour, the RGB value; for a list, `count <n>` checks the rows. `PARAMCHECK <dialog> window shown` (or `hidden`) checks whether the dialog is open. For a Properties dialog, `<dialog>` is `Describe <type>` and `<field>` the field's position, from 1. |
| `NOTICEANSWER <button>` | Which button answers the notices that follow, under `-T`: `first`, `second` or `third`. The default is `first`. |
| `FILESELECT <file>` | The next file dialog selects `<file>` without opening. A relative name is in the work directory, which each regression test has to itself. |

# Layers {#playback-layers}

Registered in `dlayer.c`. Macro > Record writes them.

| Command | What it does |
|:---|:---|
| `SETCURRLAYER <n>` | Makes layer `<n>` the current layer. |
| `LAYERS ...` | A layer's settings, written as in a layout file (`ReadLayers()`). |
| `LAYERGROUP ...` | A Layer Group, written as in a layout file (`ReadLayerGroups()`). |

# Trains {#playback-trains}

Registered in `ctrain.c`, for the train demos.

| Command | What it does |
|:---|:---|
| `TRAINSTOPGO <state>` | Stops (`STOP`) or starts (`GO`) the trains. |
| `TRAINPAUSE <ms>` | Runs the trains for `<ms>` before the script goes on. |
| `TRAINMOVIE <fps> <scale> <x> <y> <w> <h>` | Saves the trains' movement as a series of pictures. |

# Undo {#playback-undo}

Playback suspends Undo, so a demo can't test it. A script turns it back on first.

| Command | What it does |
|:---|:---|
| `UNDORESUME` | Turns Undo back on. |
| `UNDOSTEP` | Undoes the last step. |
| `REDOSTEP` | Redoes it. |

A script that tests Undo should also fail on an `UNDO ASSERT FAILED` line in the log (`cundo.c`),
as `undo` and `jsonnote` do.

# Checks {#playback-checks}

| Command | What it checks |
|:---|:---|
| `REGRESSION START` ... `REGRESSION END` | The tracks between them, written as in a layout file, against the layout at that point: each track is looked up by index and compared. See "What a `REGRESSION` block checks" in \ref advanced-optional-local-checks "Regression tests and other local checks". |
| `PARAMCHECK ...` | A dialog's value: see \ref playback-dialogs "Dialogs". |
| `VIEWCHECK <x> <y>` | The main window is centred on (x, y), to a twentieth of its size. For buttons that show something on the layout, such as Find. |
| `MAPCHECK count <n>` | The map's last full repaint drew `<n>` objects. A command that changes objects has to repaint the map. Objects drawn onto the map one at a time (new tracks, Move, Rotate) aren't counted. Fails if the map is hidden. |
| `MEMCHECK mark`, `MEMCHECK same`, `MEMCHECK max <n>` | `mark` remembers how many bytes and how many blocks `MyMalloc()` has out; `same` fails if more of either are out than at the mark (blocks, because a block of 0 bytes adds no bytes). Do the steps twice before the mark, to fill the caches, then twice more before `same`. `max` fails if more than `<n>` blocks more are out than at the mark; `<n>` can be negative, for a step that has to free something. It counts only `MyMalloc()` memory. |
| `HELP <topic>` | Opens a help topic, as the Help menu does. A topic that isn't in the built User Guide fails the test, and isn't opened. |
