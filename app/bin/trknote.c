/** \file trknote.c
 * Track notes "postits"
 */

/*  XTrkCad - Model Railroad CAD
 *  Copyright (C) 2005 Dave Bullis, 2018 Martin Fischer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "common.h"
#include "cundo.h"
#include "custom.h"
#include "dynstring.h"
#include "fileio.h"
#include "icons.h"
#include "misc.h"
#include "note.h"
#include "include/notenames.h"
#include "form.h"
#include "track.h"
#include "include/utf8convert.h"

static int log_trknote = -1;

EXPORT TRKTYP_T T_NOTE = -1;

static wDrawBitMap_p note_bm, link_bm, document_bm, json_bm;

typedef struct {
	char *icon;
	int OP;
	char * cmdName;
	char * helpKey;
	long acclKey;
} trknoteData_t;

static trknoteData_t noteTypes[] = {
	{ "sticky-note.png", OP_NOTETEXT, N_("Text Note"), "cmdTextNote", ACCL_NOTE},
	{ "sticky-link.png", OP_NOTELINK, N_("Weblink"), "cmdLinkNote", 0L},
	{ "sticky-doc.png", OP_NOTEFILE, N_("Document"), "cmdFileNote", 0L},
	{ "sticky-json.png", OP_NOTEJSON, N_("JSON Note"), "cmdJsonNote", 0L},
};

static long curNoteType;

#define NOTETYPESCOUNT COUNT(noteTypes)

/** SF #802 follow-on: user-configurable per-note-type visual properties
 * (color + marker shape), edited via the Manage Notes dialog's per-type
 * tabs. Indexed by enum noteCommands (OP_NOTETEXT..OP_NOTEJSON). Persisted
 * as an app preference (NoteTypePrefLoad()/NoteTypePrefSave() below), not
 * per-file data -- this is about the user's own visual convention for
 * telling note types apart, not layout content. Defaults below match the
 * fixed mapping originally shipped with SF #802, so an unconfigured
 * install looks unchanged. */
typedef struct {
	wDrawColor color;
	enum noteShape shape;
} noteTypeProps_t;

static noteTypeProps_t noteTypeProps[NOTETYPESCOUNT] = {
	{ (wDrawColor)wRGB(255, 215, 0), NOTE_SHAPE_SQUARE },   /* OP_NOTETEXT: gold */
	{ (wDrawColor)wRGB(0, 0, 255), NOTE_SHAPE_SQUARE },     /* OP_NOTELINK: blue */
	{ (wDrawColor)wRGB(0, 128, 0), NOTE_SHAPE_SQUARE },     /* OP_NOTEFILE: dark green */
	{ (wDrawColor)wRGB(0, 255, 255), NOTE_SHAPE_SQUARE },   /* OP_NOTEJSON: aqua */
};

#define NOTETYPEPREF_SECTION ("NoteTypes")

/* Fixed, locale-independent preference-key prefixes, one per NOTETYPESCOUNT
 * entry (index matches noteTypes[]/noteTypeProps[] order) -- deliberately
 * NOT noteTypes[].cmdName, which is a translatable display string
 * (N_("Text Note") etc.) and would change the persisted key per locale. */
static const char *noteTypePrefKey[NOTETYPESCOUNT] = {
	"Text", "Weblink", "Document", "Json"
};

/**
 * Load noteTypeProps[] from the app preference file, overriding the
 * built-in defaults above wherever the user has customized a type. Call
 * once at startup (InitTrkNote()).
 */
static void NoteTypePrefLoad(void)
{
	long rgb, shape;

	for (unsigned int i = 0; i < NOTETYPESCOUNT; i++) {
		char key[32];
		snprintf(key, sizeof key, "%s.Color", noteTypePrefKey[i]);
		if (wPrefGetInteger(NOTETYPEPREF_SECTION, key, &rgb,
		                    (long)noteTypeProps[i].color)) {
			noteTypeProps[i].color = (wDrawColor)rgb;
		}
		snprintf(key, sizeof key, "%s.Shape", noteTypePrefKey[i]);
		if (wPrefGetInteger(NOTETYPEPREF_SECTION, key, &shape,
		                    (long)noteTypeProps[i].shape) &&
		    shape >= 0 && shape < NOTE_SHAPE_COUNT) {
			noteTypeProps[i].shape = (enum noteShape)shape;
		}
	}
}

/**
 * Save noteTypeProps[] to the app preference file. Call after the Manage
 * Notes dialog's per-type tabs are applied.
 */
EXPORT void NoteTypePrefSave(void)
{
	for (unsigned int i = 0; i < NOTETYPESCOUNT; i++) {
		char key[32];
		snprintf(key, sizeof key, "%s.Color", noteTypePrefKey[i]);
		wPrefSetInteger(NOTETYPEPREF_SECTION, key, (long)noteTypeProps[i].color);
		snprintf(key, sizeof key, "%s.Shape", noteTypePrefKey[i]);
		wPrefSetInteger(NOTETYPEPREF_SECTION, key, (long)noteTypeProps[i].shape);
	}
}

/* noteTypeProps[] is file-scope static -- these four accessors are the
 * Manage Notes dialog's only way to read/write a type's color/shape,
 * matching this codebase's general preference for a narrow accessor API
 * over direct struct access (e.g. dlayergroup.c's LayerGroupHasMember()
 * and friends). All four clamp an out-of-range \p op to OP_NOTETEXT/
 * NOTE_SHAPE_SQUARE rather than reading/writing out of bounds. */
/* (int) casts below: an enum with only non-negative enumerators may be
 * given an unsigned underlying type by the compiler, making a bare
 * `op < 0` a tautologically-false comparison -- GCC accepts this silently,
 * Clang's -Wtautological-unsigned-enum-zero-compare (-Werror under CI)
 * does not. Casting to a definitely-signed type keeps the bounds check
 * genuinely portable instead of assuming a particular compiler's choice. */
EXPORT wDrawColor NoteTypeGetColor(enum noteCommands op)
{
	if ((int)op < 0 || op >= (enum noteCommands)NOTETYPESCOUNT) {
		op = OP_NOTETEXT;
	}
	return noteTypeProps[op].color;
}

EXPORT void NoteTypeSetColor(enum noteCommands op, wDrawColor color)
{
	if ((int)op < 0 || op >= (enum noteCommands)NOTETYPESCOUNT) {
		return;
	}
	noteTypeProps[op].color = color;
}

EXPORT enum noteShape NoteTypeGetShape(enum noteCommands op)
{
	if ((int)op < 0 || op >= (enum noteCommands)NOTETYPESCOUNT) {
		return NOTE_SHAPE_SQUARE;
	}
	return noteTypeProps[op].shape;
}

EXPORT void NoteTypeSetShape(enum noteCommands op, enum noteShape shape)
{
	if ((int)op < 0 || op >= (enum noteCommands)NOTETYPESCOUNT || (int)shape < 0 ||
	    shape >= NOTE_SHAPE_COUNT) {
		return;
	}
	noteTypeProps[op].shape = shape;
}


/*****************************************************************************
 * NOTE OBJECT
 */

EXPORT track_p NewNote(wIndex_t index, coOrd p, enum noteCommands command )
{
	track_p t;
	struct extraDataNote_t * xx;
	t = NewTrack(index, T_NOTE, 0, sizeof *xx);
	xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );
	xx->pos = p;
	xx->op = command;
	SetBoundingBox(t, p, p);
	return t;
}

/**
 * Draw a note's on-canvas marker in the given shape: an outline in
 * \p outlineColor (carries selection/layer-color state, resolved by the
 * caller the same way it always has been) filled with \p fillColor (the
 * note type's own configured color). The two are always two separate
 * DrawPoly() passes -- outline first, then fill on top -- so a shape can
 * gain a per-type fill color without losing the outline's existing
 * meaning.
 *
 * \param d IN drawing environment
 * \param center IN marker center (the note's position)
 * \param dist IN marker "radius" (half-width for the square, true radius
 *                for the round/polygon/star/cross shapes)
 * \param shape IN which marker shape to draw
 * \param outlineColor IN outline color
 * \param fillColor IN fill color
 */
static void DrawNoteShape(drawCmd_p d, coOrd center, DIST_T dist,
                          enum noteShape shape, wDrawColor outlineColor,
                          wDrawColor fillColor)
{
	coOrd p[12];
	int type[12];
	int n;

	switch (shape) {
	case NOTE_SHAPE_CIRCLE:
		DrawFillCircle(d, center, dist, fillColor);
		DrawArc(d, center, dist, 0.0, 360.0, FALSE, 0, outlineColor);
		return;

	case NOTE_SHAPE_STAR:
		/* 5-pointed star: 10 vertices alternating outer/inner radius. */
		n = 10;
		for (int i = 0; i < n; i++) {
			PointOnCircle(&p[i], center, (i % 2 == 0) ? dist : dist * 0.4,
			              i * 36.0);
		}
		break;

	case NOTE_SHAPE_CROSS:
	case NOTE_SHAPE_X: {
		/* 12-vertex plus-sign outline; X is the same shape rotated 45
		 * degrees around its own center. */
		DIST_T arm = dist * 0.4;
		n = 12;
		p[0].x = arm;   p[0].y = dist;
		p[1].x = arm;   p[1].y = arm;
		p[2].x = dist;  p[2].y = arm;
		p[3].x = dist;  p[3].y = -arm;
		p[4].x = arm;   p[4].y = -arm;
		p[5].x = arm;   p[5].y = -dist;
		p[6].x = -arm;  p[6].y = -dist;
		p[7].x = -arm;  p[7].y = -arm;
		p[8].x = -dist; p[8].y = -arm;
		p[9].x = -dist; p[9].y = arm;
		p[10].x = -arm; p[10].y = arm;
		p[11].x = -arm; p[11].y = dist;
		for (int i = 0; i < n; i++) {
			p[i].x += center.x;
			p[i].y += center.y;
			if (shape == NOTE_SHAPE_X) {
				Rotate(&p[i], center, 45.0);
			}
		}
		break;
	}

	case NOTE_SHAPE_SQUARE:
	default:
		if (shape == NOTE_SHAPE_DIAMOND || shape == NOTE_SHAPE_TRIANGLE ||
		    shape == NOTE_SHAPE_PENTAGON || shape == NOTE_SHAPE_HEXAGON ||
		    shape == NOTE_SHAPE_OCTAGON) {
			/* regular polygon: N points evenly spaced around a circle. */
			int sides = shape == NOTE_SHAPE_DIAMOND ? 4 :
			            shape == NOTE_SHAPE_TRIANGLE ? 3 :
			            shape == NOTE_SHAPE_PENTAGON ? 5 :
			            shape == NOTE_SHAPE_HEXAGON ? 6 : 8;
			n = sides;
			for (int i = 0; i < n; i++) {
				PointOnCircle(&p[i], center, dist, i * (360.0 / n));
			}
		} else {
			/* NOTE_SHAPE_SQUARE (and any unrecognized value): the
			 * original "square with a lopped-off corner" point set,
			 * unchanged from before this shape system existed. */
			n = 5;
			p[0].x = p[1].x = center.x - dist;
			p[2].x = p[3].x = p[4].x = center.x + dist;
			p[1].y = p[2].y = center.y - dist;
			p[3].y = p[4].y = p[0].y = center.y + dist;
			p[3].y = p[3].y - (dist / 2);
			p[4].x = p[4].x - (dist / 2);
		}
		break;
	}

	for (int i = 0; i < n; i++) {
		type[i] = 0;
	}
	DrawPoly(d, n, p, type, outlineColor, 0, DRAW_CLOSED);
	DrawPoly(d, n, p, type, fillColor, 0, DRAW_FILL);
}

/**
 * Draw the icon for a note into the drawing area
 *
 * \param t IN note
 * \param d IN drawing environment
 * \param color IN color for ico
 */

static void DrawNote(track_p t, drawCmd_p d, wDrawColor color)
{
	struct extraDataNote_t *xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );

	//while the icon is moved, draw a square with a lopped off corner
	//because CmdMove draws all selected object into tempSeg and
	//tempSegDrawFuncs doesn't have a BitMap drawing func

	/* SF #802 (+follow-on): drawn at every zoom, not just DC_SIMPLE/
	 * scale>=16 -- `color` keeps conveying selection/layer-color state
	 * (DrawTrack(), track.c), the note type's own color/shape come from
	 * noteTypeProps[] instead, see DrawNoteShape()'s own doc comment. */
	DIST_T dist = 0.8 + 0.1 * (mainD.scale - 16) / 4;
	enum noteCommands op = inDescribeCmd ? (enum noteCommands)curNoteType : xx->op;
	if ((int)op < 0 || op >= (enum noteCommands)NOTETYPESCOUNT) {
		op = OP_NOTETEXT;
	}

	DrawNoteShape(d, xx->pos, dist, noteTypeProps[op].shape, color,
	              noteTypeProps[op].color);
}

static DIST_T DistanceNote(track_p t, coOrd * p)
{
	const struct extraDataNote_t *xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );
	DIST_T d;
	d = FindDistance(*p, xx->pos);

	if (d < 3.0*(mainD.scale/12.0)) {
		return d;
	}

	return DIST_INF;
}

static void DeleteNote(track_p t)
{
	struct extraDataNote_t *xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );

	switch (xx->op) {
	case OP_NOTETEXT:
	case OP_NOTEJSON:
		if (xx->noteData.text) {
			MyFree(xx->noteData.text);
		}
		break;
	case OP_NOTEFILE:
		if (xx->noteData.fileData.path) {
			MyFree(xx->noteData.fileData.path);
		}
		if (xx->noteData.fileData.title) {
			MyFree(xx->noteData.fileData.title);
		}
		break;
	case OP_NOTELINK:
		if (xx->noteData.linkData.title) {
			MyFree(xx->noteData.linkData.title);
		}
		if (xx->noteData.linkData.url) {
			MyFree(xx->noteData.linkData.url);
		}
		break;
	default:
		break;
	}
}


/*
 * Undo (Development Issues #122): a note owns its strings, and an Undo
 * snapshot keeps its own copy of them (StoreNote()), as for compounds and
 * draws (#110). So code that changes a note's text frees the old string at
 * once, after UndoModify().
 */

#define NOTE_STRINGS_MAX (2)

/**
 * The string fields a note owns, by kind of note.
 *
 * \param xx IN the note's extra data
 * \param fields OUT pointers to the fields
 * \return how many there are
 */
static int NoteStrings( struct extraDataNote_t * xx,
                        char ** fields[NOTE_STRINGS_MAX] )
{
	switch (xx->op) {
	case OP_NOTETEXT:
	case OP_NOTEJSON:
		fields[0] = &xx->noteData.text;
		return 1;
	case OP_NOTELINK:
		fields[0] = &xx->noteData.linkData.title;
		fields[1] = &xx->noteData.linkData.url;
		return 2;
	case OP_NOTEFILE:
		fields[0] = &xx->noteData.fileData.path;
		fields[1] = &xx->noteData.fileData.title;
		return 2;
	default:
		return 0;
	}
}

static dynArr_t noteUndo_da;

/**
 * Copy a note's strings for an Undo snapshot. Layout: for each string its
 * size with the terminating NUL (0 for none), then its bytes.
 *
 * \param trk IN the note
 * \param data OUT the copy, valid until the next call
 * \param len OUT its size
 * \return TRUE if the note has strings
 */
static BOOL_T StoreNote( track_p trk, void ** data, long * len )
{
	struct extraDataNote_t *xx = GET_EXTRA_DATA( trk, T_NOTE, extraDataNote_t );
	char ** fields[NOTE_STRINGS_MAX];
	int cnt = NoteStrings( xx, fields );
	if ( cnt == 0 ) {
		return FALSE;
	}
	DYNARR_RESET( char, noteUndo_da );
	for ( int inx = 0; inx < cnt; inx++ ) {
		const char * str = *fields[inx];
		long size = str ? (long)strlen( str ) + 1 : 0;
		int off = noteUndo_da.cnt;
		DYNARR_SET( char, noteUndo_da, off + (int)(sizeof size + size) );
		memcpy( &DYNARR_N( char, noteUndo_da, off ), &size, sizeof size );
		if ( size > 0 ) {
			memcpy( &DYNARR_N( char, noteUndo_da, off + sizeof size ), str, size );
		}
	}
	*data = &DYNARR_N( char, noteUndo_da, 0 );
	*len = noteUndo_da.cnt;
	return TRUE;
}

/**
 * Give a note new strings from an Undo snapshot's copy (StoreNote()). The
 * snapshot is read again on every Undo or Redo, so the note gets copies.
 *
 * \param trk IN the note, with the snapshot's extra data
 * \param data IN the copy
 * \param len IN its size
 * \return TRUE if the copy is good; the note is not changed otherwise
 */
static BOOL_T ReplayNote( track_p trk, void * data, long len )
{
	struct extraDataNote_t *xx = GET_EXTRA_DATA( trk, T_NOTE, extraDataNote_t );
	char ** fields[NOTE_STRINGS_MAX];
	int cnt = NoteStrings( xx, fields );
	const char * cp = data;
	const char * end = cp + len;
	// Check the sizes before allocating anything
	const char * check = cp;
	for ( int inx = 0; inx < cnt; inx++ ) {
		long size;
		if ( end - check < (long)sizeof size ) {
			return FALSE;
		}
		memcpy( &size, check, sizeof size );
		check += sizeof size;
		if ( size < 0 || end - check < size ||
		     ( size > 0 && check[size-1] != '\0' ) ) {
			return FALSE;
		}
		check += size;
	}
	if ( cnt == 0 || check != end ) {
		return FALSE;
	}
	for ( int inx = 0; inx < cnt; inx++ ) {
		long size;
		memcpy( &size, cp, sizeof size );
		cp += sizeof size;
		*fields[inx] = size > 0 ? memdup( cp, size ) : NULL;
		cp += size;
	}
	return TRUE;
}

/**
 * Free the strings a note's extra data owns, before Undo gives it the
 * snapshot's copies (ReadObject(), cundo.c).
 *
 * \param extra IN a copy of the note's extra data
 */
static void ReleaseNote( void * extra )
{
	char ** fields[NOTE_STRINGS_MAX];
	int cnt = NoteStrings( extra, fields );
	for ( int inx = 0; inx < cnt; inx++ ) {
		MyFree( *fields[inx] );
	}
}

/**
 * Give a note back its strings after Undo read a snapshot without a copy (a
 * deleted object's) over its extra data.
 *
 * \param extra IN OUT the extra data read from the snapshot
 * \param live IN a copy of the extra data the note had before
 */
static void KeepNote( void * extra, const void * live )
{
	struct extraDataNote_t * xx = extra;
	const struct extraDataNote_t * lx = live;
	if ( xx->op == lx->op ) {
		xx->noteData = lx->noteData;
	}
}


#if 0
/**
 * Get the delimited marker for the current note. Markers start and end with
 * a delimiter. The marker itself is a single digit number. For plain text notes
 * no marker is used for backwards compatibility
 *
 * \param command IN the note's command code
 * \return a pointer to the marker string.
 */

static char *
GetNoteMarker(enum noteCommands command )
{
	static char marker[2 * sizeof(DELIMITER) + 3];

	switch (command) {
	case OP_NOTEFILE:
	case OP_NOTELINK:
		sprintf(marker, DELIMITER "%d" DELIMITER, command);
		break;
	case OP_NOTETEXT:
	default:
		*marker = '\0';
		break;
	}
	return(marker);
}
#endif

/**
 * Write the note to file. Handles the complete syntax for a note statement
 *
 * \param t IN pointer to the note track element
 * \param f IN file handle for writing
 * \return TRUE for success
 */

static BOOL_T WriteNote(track_p t, FILE * f)
{
	struct extraDataNote_t *xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );
	BOOL_T rc = TRUE;

	rc &= fprintf(f, "NOTE %d %u 0 0 %0.6f %0.6f 0 %d", GetTrkIndex(t),
	              GetTrkLayer(t),
	              xx->pos.x, xx->pos.y, xx->op )>0;

	char *s[2] = { NULL, NULL };
	switch (xx->op) {
	case OP_NOTETEXT:
	case OP_NOTEJSON:
		s[0]=ConvertToEscapedText( xx->noteData.text );
		break;
	case OP_NOTELINK:
		s[0]=ConvertToEscapedText( xx->noteData.linkData.url );
		s[1]=ConvertToEscapedText( xx->noteData.linkData.title );
		break;
	case OP_NOTEFILE:
		s[0]=ConvertToEscapedText( xx->noteData.fileData.path );
#ifdef UTFCONVERT
		// Text is UTF-8 everywhere, but a file name is in the system code
		// page on Windows, as fopen() needs it; the file is UTF-8
		s[0] = Convert2UTF8( s[0] );
#endif
		s[1]=ConvertToEscapedText( xx->noteData.fileData.title );
		break;
	default:
		CHECKMSG( FALSE, ( "WriteNote: %d", xx->op ) );
	}
	rc &= fprintf( f, " \"%s\"", s[0] )>0;
	MyFree(s[0]);
	if ( s[1] ) {
		rc &= fprintf( f, " \"%s\"", s[1] )>0;
		MyFree( s[1] );
	}
	rc &= fprintf( f, "\n" )>0;

	return rc;
}

/**
 * Read a track note aka postit
 *
 * \param line
 */

static BOOL_T
ReadTrackNote(char *line)
{
	track_p t;
	int size;
	char * cp;
	struct extraDataNote_t *xx;
	wIndex_t index;
	wIndex_t layer;
	coOrd pos;
	DIST_T elev;
	char *noteText;
	enum noteCommands noteType;
	char * sText;

	if (!GetArgs(line + 5, paramVersion < 3 ? "XXpYdc" : paramVersion < 9 ?
	             "dL00pYdc" : "dL00pfdc",
	             &index, &layer, &pos, &elev, &size, &cp)) {
		return FALSE;
	}

	if ( paramVersion >= VERSION_INLINENOTE ) {
		noteType = size;
		t = NewNote(index, pos, noteType);
		SetTrkLayer(t, layer);

		xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );
		switch (noteType) {
		case OP_NOTETEXT:
		case OP_NOTEJSON:
			if ( !GetArgs( cp, "qc", &sText, &cp ) ) {
				return FALSE;
			}
			xx->noteData.text = sText;
			break;
		case OP_NOTELINK:
			if ( !GetArgs( cp, "qc", &sText, &cp ) ) {
				return FALSE;
			}
			xx->noteData.linkData.url = sText;
			if ( !GetArgs( cp, "qc", &sText, &cp ) ) {
				return FALSE;
			}
			xx->noteData.linkData.title = sText;
			break;
		case OP_NOTEFILE:
			if ( !GetArgs( cp, "qc", &sText, &cp ) ) {
				return FALSE;
			}
#ifdef UTFCONVERT
			ConvertUTF8ToSystem( sText );
#endif
			xx->noteData.fileData.path = sText;
			if ( !GetArgs( cp, "qc", &sText, &cp ) ) {
				return FALSE;
			}
			xx->noteData.fileData.title = sText;
			xx->noteData.fileData.inArchive = FALSE;
			break;
		default:
			CHECKMSG( FALSE, ( "ReadNote: %d", noteType ) );
		}
	} else {
		noteText = ReadMultilineText();

		noteType = OP_NOTETEXT;

		if( !strncmp(noteText, DELIMITER, strlen( DELIMITER )) &&
		    !strncmp(noteText + strlen(DELIMITER) + 1, DELIMITER, strlen(DELIMITER)) &&
		    noteText[strlen(DELIMITER)] - '0' > 0 &&
		    noteText[strlen(DELIMITER)] - '0' <= OP_NOTEFILE) {
			noteType = noteText[strlen(DELIMITER)] - '0';
		}

		t = NewNote(index, pos, noteType);
		SetTrkLayer(t, layer);

		xx = GET_EXTRA_DATA( t, T_NOTE, extraDataNote_t );

		switch (noteType) {
		case OP_NOTETEXT:
			xx->noteData.text = MyStrdup(noteText);
			break;
		case OP_NOTELINK: {
			char *ptr;
			ptr = strtok(noteText, " ");
			xx->noteData.linkData.url = MyStrdup(ptr + 2 * strlen(DELIMITER) + 1);
			xx->noteData.linkData.title = MyStrdup(noteText + strlen(ptr) + 1);
			break;
		}
		case OP_NOTEFILE: {
			char *ptr;
			ptr = strtok(noteText + 2 * strlen(DELIMITER) + 1, "\"");
			xx->noteData.fileData.path = MyStrdup(ptr);
			xx->noteData.fileData.title = MyStrdup(ptr + strlen(ptr) + 2 );
			xx->noteData.fileData.inArchive = FALSE;
			break;
		}
		case OP_NOTEJSON:
			/* Unreachable by construction: JSON Note postdates this legacy
			 * pre-v12 multiline format entirely, and the bound check above
			 * ("<= OP_NOTEFILE") already excludes it from noteType. Listed
			 * explicitly (not via a catch-all default) so -Wswitch still
			 * warns if a future op value is added here without a decision
			 * being made about it. */
			break;

		}
		MyFree(noteText);
	}
	return TRUE;
}

/**
 * Handle reading of NOTE
 *
 * \param line IN complete line with NOTE statement
 */

static BOOL_T
ReadNote(char * line)
{
	if (strncmp(line, "NOTE MAIN", 9) == 0) {
		return ReadMainNote(line);
	} else {
		return ReadTrackNote(line);
	}
}

static void MoveNote(track_p trk, coOrd orig)
{
	struct extraDataNote_t * xx = GET_EXTRA_DATA( trk, T_NOTE, extraDataNote_t );
	xx->pos.x += orig.x;
	xx->pos.y += orig.y;
	SetBoundingBox(trk, xx->pos, xx->pos);
}


static void RotateNote(track_p trk, coOrd orig, ANGLE_T angle)
{
	struct extraDataNote_t * xx = GET_EXTRA_DATA( trk, T_NOTE, extraDataNote_t );
	Rotate(&xx->pos, orig, angle);
	SetBoundingBox(trk, xx->pos, xx->pos);
}

static void RescaleNote(track_p trk, FLOAT_T ratio)
{
	struct extraDataNote_t * xx = GET_EXTRA_DATA( trk, T_NOTE, extraDataNote_t );
	xx->pos.x *= ratio;
	xx->pos.y *= ratio;
}

static void DescribeNote(track_p trk, char * str, CSIZE_T len)
{
	if (IsLinkNote(trk)) {
		DescribeLinkNote(trk, str, len);
	} else if (IsFileNote(trk)) {
		DescribeFileNote(trk, str, len);
	} else if (IsJsonNote(trk)) {
		DescribeJsonNote(trk, str, len);
	} else {
		DescribeTextNote(trk, str, len);
	}
}

static void ActivateNote(track_p trk)
{
	if (IsLinkNote(trk) ) {
		ActivateLinkNote(trk);
	}
	if (IsFileNote(trk)) {
		ActivateFileNote(trk);
	}
}

static BOOL_T QueryNote( track_p trk, int query )
{
	switch ( query ) {
	case Q_IS_ACTIVATEABLE:;
		if (IsFileNote(trk)) { return TRUE; }
		if (IsLinkNote(trk)) { return TRUE; }
		break;
	default:
		return FALSE;
	}
	return FALSE;
}

/**
 * Regression check: does the actual note match the expected one? Compares
 * position, type and content (text, link title and URL, or file title and
 * path).
 *
 * \param trk1 IN actual note
 * \param trk2 IN expected note
 * \return TRUE if they match; otherwise FALSE, with the difference appended
 *         to message
 */
static wBool_t CompareNote( track_cp trk1, track_cp trk2 )
{
	const struct extraDataNote_t *xx1 = GET_EXTRA_DATA( trk1, T_NOTE,
	                                    extraDataNote_t );
	const struct extraDataNote_t *xx2 = GET_EXTRA_DATA( trk2, T_NOTE,
	                                    extraDataNote_t );
	char * cp = message + strlen(message);
	REGRESS_CHECK_POS( "Pos", xx1, xx2, pos )
	REGRESS_CHECK_INT( "Op", xx1, xx2, op )
	/* What the note says, not only where it is: without this a demo could
	 * save the wrong text, or a JSON note the wrong JSON, and still pass. */
	switch ( xx1->op ) {
	case OP_NOTETEXT:
	case OP_NOTEJSON:
		REGRESS_CHECK_STR( "Text", xx1, xx2, noteData.text )
		break;
	case OP_NOTELINK:
		REGRESS_CHECK_STR( "Title", xx1, xx2, noteData.linkData.title )
		REGRESS_CHECK_STR( "Url", xx1, xx2, noteData.linkData.url )
		break;
	case OP_NOTEFILE:
		REGRESS_CHECK_STR( "Title", xx1, xx2, noteData.fileData.title )
		REGRESS_CHECK_STR( "Path", xx1, xx2, noteData.fileData.path )
		break;
	default:
		break;
	}
	return TRUE;
}

static trackCmd_t noteCmds = {
	"NOTE",
	DrawNote,
	DistanceNote,
	DescribeNote,
	DeleteNote,
	WriteNote,
	ReadNote,
	MoveNote,
	RotateNote,
	RescaleNote,
	NULL,		/* audit */
	NULL,		/* getAngle */
	NULL,		/* split */
	NULL,		/* traverse */
	NULL,		/* enumerate */
	NULL,		/* redraw */
	NULL,       /*trim*/
	NULL,       /*merge*/
	NULL,       /*modify*/
	NULL,       /*getLength*/
	NULL,       /*getTrackParams*/
	NULL,       /*moveEndPt*/
	QueryNote,  /*query*/
	NULL,       /*ungroup*/
	NULL,       /*flip*/
	NULL,       /*drawPositionIndicator*/
	NULL,       /*advancePositionIndicator*/
	NULL,       /*checkTraverse*/
	NULL,	    /*makeParallel*/
	NULL,       /*drawDesc*/
	NULL,       /*rebuildSegs*/
	ReplayNote, /*replayData*/
	StoreNote,  /*storeData*/
	ActivateNote,
	CompareNote,
	ReleaseNote,
	KeepNote
};

/*****************************************************************************
 * NOTE COMMAND
 */



static STATUS_T CmdNote(wAction_t action, coOrd pos)
{
	static coOrd oldPos;
	static int state_on = FALSE;

	switch (action) {
	case C_START:
		InfoMessage(_("Place a note on the layout"));
		curNoteType = VP2L(commandContext);
		return C_CONTINUE;

	case C_DOWN:
		state_on = TRUE;
		oldPos = pos;
		return C_CONTINUE;

	case C_MOVE:
		oldPos = pos;
		return C_CONTINUE;

	case C_UP:
		UndoStart(_("New Note"), "New Note");
		state_on = FALSE;

		switch (curNoteType) {
		case OP_NOTETEXT:
			NewTextNoteUI(pos);
			break;
		case OP_NOTELINK:
			NewLinkNoteUI(pos);
			break;
		case OP_NOTEFILE:
			NewFileNoteUI(pos);
			break;
		case OP_NOTEJSON:
			NewJsonNoteUI(pos);
			break;
		default:
			if ( log_trknote < 0 ) { log_trknote = LogFindIndex( "trknote" ); }
			LOG( log_trknote, 1, ( "unexpected curNoteType %d in CmdNote\n", curNoteType ) )
			break;
		}

		return C_CONTINUE;

	case C_REDRAW:
		if (state_on) {
			switch (curNoteType) {
			case OP_NOTETEXT:
				DrawBitMap(&tempD, oldPos, note_bm, normalColor);
				break;
			case OP_NOTELINK:
				DrawBitMap(&tempD, oldPos, link_bm, normalColor);
				break;
			case OP_NOTEFILE:
				DrawBitMap(&tempD, oldPos, document_bm, normalColor);
				break;
			case OP_NOTEJSON:
				DrawBitMap(&tempD, oldPos, json_bm, normalColor);
				break;
			default:
				if ( log_trknote < 0 ) { log_trknote = LogFindIndex( "trknote" ); }
				LOG( log_trknote, 1, ( "unexpected curNoteType %d in CmdNote\n", curNoteType ) )
				break;
			}
		}
		return C_CONTINUE;

	case C_CANCEL:
		DescribeDone( NULL );
		state_on = FALSE;
		return C_CONTINUE;
	default:
		if ( log_trknote < 0 ) { log_trknote = LogFindIndex( "trknote" ); }
		LOG( log_trknote, 1, ( "unexpected action %d in CmdNote\n", action ) )
		break;
	}

	return C_CONTINUE;
}

/**
 * Parse a "MANAGENOTES ..." file-format line (SF #800 phase 3):
 *   MANAGENOTES "\<name\>"
 * registers \<name\> into the Manage Notes registry (notenames.h). A
 * malformed line is silently ignored, same convention as ReadLayerGroups().
 *
 * The keyword is "MANAGENOTES", not the shorter "NOTENAME" originally
 * used -- found live via Xvfb save/reload testing that ReadTrack()'s
 * object-type dispatch (track.c) does a plain prefix strncmp() against
 * every registered track type name with no word-boundary check, so a
 * line starting with "NOTENAME " was silently swallowed by the "NOTE"
 * track-object reader instead of ever reaching this function -- it tried
 * to parse the remainder ("NAME \"kind\"") as NOTE's own numeric fields
 * and failed with a confusing "expected integer" error. "MANAGENOTES"
 * doesn't collide with any registered track type name.
 *
 * \param line IN the remainder of the line after "MANAGENOTES "
 */
void ReadNoteNames(char *line)
{
	char *name;

	if (!GetArgs(line, "q", &name)) {
		return;
	}
	NoteNameAdd(name);
	MyFree(name);
}

/**
 * Write every registered Manage Notes name (notenames.h) to the layout
 * file as its own "MANAGENOTES" line (SF #800 phase 3).
 *
 * \param[in] f open file handle
 * \return TRUE on success
 */
BOOL_T WriteNoteNames(FILE *f)
{
	BOOL_T rc = TRUE;

	for (int i = 0; i < NoteNameCount(); i++) {
		rc &= fprintf(f, "MANAGENOTES \"%s\"\n", NoteNameAt(i)) > 0;
	}

	return rc;
}

void InitTrkNote(wMenu_p menu)
{
	note_bm = wDrawBitMapCreate(mainD.d, 8, 8, XTRKCAD_SYMBOLS_PATH, "note.png");
	link_bm = wDrawBitMapCreate(mainD.d, 8, 8, XTRKCAD_SYMBOLS_PATH, "link.png");
	document_bm = wDrawBitMapCreate(mainD.d, 8, 8, XTRKCAD_SYMBOLS_PATH,
	                                "clip.png");
	json_bm = wDrawBitMapCreate(mainD.d, 8, 8, XTRKCAD_SYMBOLS_PATH,
	                            "note-json.png");

	ButtonGroupBegin(_("Notes"), "cmdNoteCmd", _("Add notes"));
	for (int i = 0; i < NOTETYPESCOUNT; i++) {
		trknoteData_t *nt;
		wIcon_p icon;

		nt = noteTypes + i;
		icon = CreateToolbarIconFromResource(nt->icon);
		AddMenuButton(menu, CmdNote, nt->helpKey, _(nt->cmdName), icon, LEVEL0_50,
		              IC_STICKY | IC_POPUP2, nt->acclKey, I2VP(nt->OP));
	}
	ButtonGroupEnd();

	T_NOTE = InitObject(&noteCmds);

	NoteTypePrefLoad();
}
