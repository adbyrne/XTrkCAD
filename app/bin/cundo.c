/** \file cundo.c
 * Undo / redo functions.
 */

/*  XTrkCad - Model Railroad CAD
 *  Copyright (C) 2005 Dave Bullis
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

/*
 * Implements Undo/Redo
 *
 * Each action/change (New/Modify/Delete) is recorded by UndoNew(), UndoModify(), UndoDelete() within an undo transaction (initiated by UndoStart().
 *
 * New tracks are added to the end of the tracklist (headed by to_first).
 *
 * Modify/Delete generate an undo record (WriteObject) in undoStream.
 * Each record contains:
 *  - op (ModifyOp or DeleteOp)
 *  - address for the existing track
 *  - copy of the track
 *  - endpts, extradata, extra-extradata
 *
 *  Undo pulls records from the undoStream (ReadObject) for the current transaction
 *  to recreate modified and deleted tracks.
 *  New tracks are snipped from the tracklist
 *
 * A step that reorders the track list (Move Objects Above/Below) records the
 * order first (UndoRecordOrder()): Undo puts that order back and Redo the one
 * the step left. Without it the step's new tracks would no longer be the
 * list's tail, which is where Undo takes them off.
 *
 * Undone records can be copied to redoStream for subsequent redo ops
 *
 * The undo transactions are stored in a circular buffer (undoStack).
 * When this buffer wraps around, the old transaction is recycled,
 * At this point, any DeleteOp records in the old transaction are processed
 * (DeleteInStream) and the deleted track is Free'd
 *
 * The streams are expandable ring buffers.
 * When the transaction buffer wraps, the unreferenced start of the undoStreams is trimmed.
 * THe redoStream is purged for every transaction.
 *
 *
 * Note on Delete
 *
 * UndoDelete does 2 things:
 * 1 Marks the track's transaction record with DeleteOp
 *   When the transaction record is recycled, the old track object will be Free'd.
 * 2 Sets the .delete flag in the track object
 *   For the most part (except dcar.c and cundo.c) IsTrackDeleted() is used in CHECKs
 *   There are a few cases where we have to deal with deleted track.
 *   In general, we do not need to look inside a deleted track and
 *   GET_EXTRA_DATA will complain if we try (FreeTrack is the exception)
 */

#include "cselect.h"
#include "custom.h"
#include "fileio.h"
#include "paths.h"
#include "track.h"
// We need to fiddle with the track list
#include "trackx.h"	// tempTrk, to_first, to_last
#include "trkendpt.h"
#include "draw.h"
#include "cundo.h"
#include "common-ui.h"
#include "ctrain.h"

#include "undostream.h"

/*****************************************************************************
 *
 * UNDO
 *
 */

/** @logcmd @showrefby `undo=n` `cundo.c` — undo/redo transaction stack (`InitCmdUndo`); see also
 * `undostream.c`'s separate `undo` registration for the underlying stream I/O */
static int log_undo = 0;	/**< loglevel, can only be set at compile time */

#define UNDO_STACK_SIZE (10)

typedef struct {
	wIndex_t modCnt;
	wIndex_t newCnt;
	wIndex_t delCnt;
	wIndex_t trackCount;
	track_p newTrks;
	uintptr_t undoStart;
	uintptr_t undoEnd;
	uintptr_t redoStart;
	uintptr_t redoEnd;
	BOOL_T needRedo;
	track_p * oldTail;
	track_p * newTail;
	char * label;
	dynArr_t deferFree_da;
	dynArr_t order_da;	/**< track list order before the step, or empty */
	dynArr_t redoOrder_da;	/**< track list order the step left, for Redo */
	dynArr_t new_da;	/**< the step's new tracks, in creation order */
} undoStack_t, *undoStack_p;

static undoStack_t undoStack[UNDO_STACK_SIZE];
static wIndex_t undoHead = -1;
static BOOL_T undoActive = FALSE;
static int doCount = 0;
static int undoCount = 0;

static char ModifyOp = 1;
static char DeleteOp = 2;

#define INC_UNDO_INX( INX ) {\
		if (++(INX) >= UNDO_STACK_SIZE) \
			(INX) = 0; \
		}
#define DEC_UNDO_INX( INX ) {\
		if (--(INX) < 0) \
			(INX) = UNDO_STACK_SIZE-1; \
		}

static stream_t undoStream;
static stream_t redoStream;

static BOOL_T needAttachTrains = FALSE;
static void (*undoStartHook)( int ) = NULL;

/**
 * Call \a hook at the end of every UndoStart() that opens a step, with the
 * step's slot in the Undo stack. Nothing has changed yet at that point, so
 * the hook sees the layout as it was before the step. NULL removes it.
 * Only the Undo/Redo test uses it (-Tundo:&lt;demo&gt;, macro.c).
 */
void UndoSetStartHook( void (*hook)( int slot ) )
{
	undoStartHook = hook;
}

/** Number of steps Undo can take back now. */
int UndoDoneCount( void )
{
	return doCount;
}

/** Slot of the step the next Undo takes back. */
int UndoHeadSlot( void )
{
	return undoHead;
}

/** Label of the step the next Undo takes back, e.g. "Move Tracks". */
const char * UndoHeadLabel( void )
{
	if ( undoHead < 0 || undoStack[undoHead].label == NULL ) {
		return "";
	}
	return undoStack[undoHead].label;
}

void UndoResume( void )
{
	LOG( log_undo, 1, ( "UndoResume()\n" ) )
	undoActive = TRUE;
}

void UndoSuspend( void )
{
	LOG( log_undo, 1, ( "UndoSuspend()\n" ) )
	undoActive = FALSE;
}

/**
 * Whether Undo is recording changes, so that code which suspends it for a
 * while (UndoSuspend()) can put it back as it was.
 *
 * \return TRUE if Undo is active
 */
BOOL_T UndoIsActive( void )
{
	return undoActive;
}


static void DumpStream( FILE * outf, stream_p stream, const char * name )
{
	long binx;
	long i, j;
	uintptr_t off;
	int zeroCnt;
	static const char zeros[16] = { 0 };
	fprintf( outf, "Dumping %s\n", name );
	off = stream->startBInx*BSTREAM_SIZE;
	zeroCnt = 0;
	for ( binx=0; binx<stream->stream_da.cnt; binx++ ) {
		streamBlocks_p blk = DYNARR_N( streamBlocks_p, stream->stream_da, binx );
		for ( i=0; i<BSTREAM_SIZE; i+= 16 ) {
			if ( memcmp( &((*blk)[i]), zeros, 16 ) == 0 ) {
				zeroCnt++;
			} else {
				if ( zeroCnt == 2 ) {
					fprintf( outf, "%6.6lx 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n",
					         (unsigned long)off-16 );
				}
				zeroCnt = 0;
			}
			if ( zeroCnt <= 1 ) {
				fprintf( outf, SLOG_FMT" ", off );
				for ( j=0; j<16; j++ ) {
					fprintf( outf, "%2.2x ", (unsigned char)((*blk)[i+j]) );
				}
				fprintf( outf, "\n" );
			} else if ( zeroCnt == 3 ) {
				fprintf( outf, SLOG_FMT" .. .. .. .. .. .. .. .. .. .. .. .. .. .. .. ..\n",
				         off );
			}
			off += 16;
		}
	}
	if ( zeroCnt > 2 ) {
		fprintf( outf, SLOG_FMT" 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n",
		         off-16 );
	}
}

BOOL_T UndoFail( char * cause, uintptr_t val, char * fileName,
                 int lineNumber )
{
	int inx, cnt;
	FILE * outf;
	time_t clock;
	char *temp;
	if (bRunTests) {
		// Headless regression run: NoticeMessage() is a modal dialog that
		// would hang forever waiting for a click that never comes. Log
		// instead — the diagnostics below still get written to sUndoF.
		lprintf( "UNDO ASSERT FAILED: %s @ %s:%d (val=%lld)\n", cause, fileName,
		         lineNumber, (long long)val );
	} else {
		NoticeMessage( MSG_UNDO_ASSERT, _("Ok"), NULL, fileName, lineNumber, val, val,
		               cause );
	}
	MakeFullpath(&temp, workingDir, sUndoF, NULL);
	outf = fopen( temp, "a+" );
	free(temp);
	if ( outf == NULL ) {
		if (bRunTests) {
			lprintf( "UndoFail: could not open trace file: %s\n", strerror(errno) );
		} else {
			NoticeMessage(  MSG_OPEN_FAIL, _("Ok"), NULL, _("Undo Trace"), temp,
			                strerror(errno) );
		}
		return FALSE;
	}
	time( &clock );

	fprintf(outf, "\nUndo Assert: %s @ %s:%d (%s)\n", cause, fileName, lineNumber,
	        ctime(&clock) );
	fprintf(outf, "Val = %lld(" SLOG_FMT ")\n", (long long)val, val );
	fprintf(outf, "to_first="SLOG_FMT", to_last="SLOG_FMT"\n", (uintptr_t)to_first,
	        (uintptr_t)to_last );
	fprintf(outf, "undoHead=%d, doCount=%d, undoCount=%d\n", undoHead, doCount,
	        undoCount );
	if (undoHead >= 0 && undoHead < UNDO_STACK_SIZE) {
		inx=undoHead;
	} else {
		inx = 0;
	}
	for (cnt=0; cnt<UNDO_STACK_SIZE; cnt++) {
		undoStack_p us = &undoStack[inx];
		fprintf( outf,
		         "US[%d]: M:%d N:%d D:%d TC:%d NT:"SLOG_FMT" OT:"SLOG_FMT" NT:"SLOG_FMT" US:"SLOG_FMT" UE:"SLOG_FMT" RS:"SLOG_FMT" RE:"SLOG_FMT" NR:%d\n",
		         inx, us->modCnt, us->newCnt, us->delCnt, us->trackCount,
		         (uintptr_t)us->newTrks, (uintptr_t)us->oldTail, (uintptr_t)us->newTail,
		         us->undoStart, us->undoEnd, us->redoStart, us->redoEnd, us->needRedo );
		INC_UNDO_INX(inx);
	}
	fprintf( outf, "Undo: SBI:%ld E:"SLOG_FMT" C:"SLOG_FMT" SC:%d SM:%d\n",
	         undoStream.startBInx, undoStream.end, undoStream.curr, undoStream.stream_da.cnt,
	         undoStream.stream_da.max );
	fprintf( outf, "Redo: SBI:%ld E:"SLOG_FMT" C:"SLOG_FMT" SC:%d SM:%d\n",
	         redoStream.startBInx, redoStream.end, redoStream.curr, redoStream.stream_da.cnt,
	         redoStream.stream_da.max );
	DumpStream( outf, &undoStream, "undoStream" );
	DumpStream( outf, &redoStream, "redoStream" );
	Rdump(outf);
	fclose( outf );
	UndoClear();
	UndoStart( "undoFail", "undoFail" );
	return FALSE;
}



BOOL_T WriteObject( stream_p stream, char op, track_p trk )
{
	void * buff = NULL;
	long len = 0;
	if (!WriteStream( stream, &op, sizeof op ) ||
	    !WriteStream( stream, &trk, sizeof trk ) ||
	    !WriteStream( stream, trk, sizeof *trk ) ||
	    !WriteStream( stream, trk->endPt, EndPtSize(trk->endCnt) ) ||
	    !WriteStream( stream, trk->extraData, trk->extraSize )) {
		return FALSE;
	}
	/* Add a copy of the any type specific data before it is tampered with, for example */
	if ( !IsTrackDeleted(trk) ) {
		StoreTrackData(trk,&buff,&len);
	} else {
		len = 0;
		buff = NULL;
	}
	if (!WriteStream( stream, &len, sizeof len )) {
		return FALSE;
	}
	if (len)
		if (!WriteStream( stream, buff, len )) {
			return FALSE;
		}
	return TRUE;
}


/**
 * Read an object from a stream
 *
 * \param stream
 * \param needRedo copy current object to redoStream
 *
 */
static BOOL_T ReadObject( stream_p stream, BOOL_T needRedo )
{
	track_p trk;
	track_t tempTrk;
	char op;
	if (!ReadStream( stream, &op, sizeof op )) {
		return FALSE;
	}
	if (!ReadStream( stream, &trk, sizeof trk )) {
		return FALSE;
	}
	LOG( log_undo, 4, ( "     @ " SLOG_FMT " %s\n", stream->curr-1,
	                    op==ModifyOp?"Mod":"Del" ) );
	if (needRedo) {
		if (!WriteObject( &redoStream, op, trk )) {
			return FALSE;
		}
	}
	if (!ReadStream( stream, &tempTrk, sizeof tempTrk )) {
		return FALSE;
	}
	if (op == ModifyOp) {
		UASSERT( (op==ModifyOp) && !IsTrackDeleted(&tempTrk), GetTrkIndex(&tempTrk) );
	}
	// op==DeleteOp does not imply that tmpTrk.delete == TRUE: SetDeleteOpInStream
	if (tempTrk.endCnt != trk->endCnt) {
		tempTrk.endPt = MyRealloc( trk->endPt, EndPtSize(tempTrk.endCnt) );
	} else {
		tempTrk.endPt = trk->endPt;
	}
	if (!ReadStream( stream, tempTrk.endPt, EndPtSize(tempTrk.endCnt) )) {
		return FALSE;
	}
	// Reading the snapshot overwrites the extra data, and with it the
	// pointers to the arrays the object owns. A type that owns arrays keeps
	// a copy of each in its snapshots (StoreTrackData()), so keep the live
	// pointers here: they're freed below if the snapshot brings copies, or
	// put back if it doesn't (Development Issues #110).
	void * live = NULL;
	if ( OwnsTrackData( trk->type ) && trk->extraData && trk->extraSize > 0 ) {
		live = memdup( trk->extraData, trk->extraSize );
	}
	if (tempTrk.extraSize != trk->extraSize) {
		tempTrk.extraData = (extraDataBase_t*)MyRealloc( trk->extraData,
		                    tempTrk.extraSize );
	} else {
		tempTrk.extraData = trk->extraData;
	}
	if (!ReadStream( stream, tempTrk.extraData, tempTrk.extraSize )) {
		MyFree( live );
		return FALSE;
	}
	long Addsize;
	/* Fix up pts to be as big as it was before -> because it may have changed since */
	if (!ReadStream (stream, &Addsize, sizeof Addsize)) {
		MyFree( live );
		return FALSE;
	}
	BOOL_T replayed = FALSE;
	if (Addsize) {
		void * tempBuff = MyMalloc(Addsize);
		if (!ReadStream( stream, tempBuff, Addsize )) {
			MyFree( tempBuff );
			MyFree( live );
			return FALSE;
		}
		if ( ! IsTrackDeleted(&tempTrk) &&
		     ReplayTrackData(&tempTrk, tempBuff, Addsize) ) {
			// The copies replace the arrays the object had
			if ( live ) {
				ReleaseTrackData( trk->type, live );
			}
			replayed = TRUE;
		}
		MyFree(tempBuff);
	}
	if ( live && !replayed ) {
		// A deleted object's snapshot has no copies, and its pointers may be
		// to arrays freed since: the object keeps the ones it has
		KeepTrackData( trk->type, tempTrk.extraData, live );
	}
	MyFree( live );
	if ( ! IsTrackDeleted(&tempTrk) ) {
		RebuildTrackSegs(&tempTrk);        //If we had an array of Segs - recreate it
	}
	if (recordUndo) { Rprintf( "Restore T%D(%d) @ "SLOG_FMT"\n", trk->index, tempTrk.index, (uintptr_t)trk ); }
	tempTrk.index = trk->index;
	tempTrk.next = trk->next;
	if ( (tempTrk.bits&TB_CARATTACHED) != 0 ) {
		needAttachTrains = TRUE;
	}
	tempTrk.bits &= ~TB_TEMPBITS;
	*trk = tempTrk;
	if (!IsTrackDeleted(trk)) {
		ClrTrkElev( trk );
	}
	return TRUE;
}


static BOOL_T RedrawInStream( stream_p stream, uintptr_t start, uintptr_t end,
                              BOOL_T draw )
{
	char op;
	track_p trk;
	track_t tempTrk;
	stream->curr = start;
	while (stream->curr < end ) {
		if (!ReadStream( stream, &op, sizeof op ) ||
		    !ReadStream( stream, &trk, sizeof trk ) ||
		    !ReadStream( stream, &tempTrk, sizeof tempTrk ) ) {
			return FALSE;
		}
		stream->curr += tempTrk.extraSize + EndPtSize(tempTrk.endCnt);
		long Addsize;
		if (!ReadStream( stream, &Addsize, sizeof Addsize )) {
			return FALSE;
		}
		stream->curr += Addsize;
		if (!IsTrackDeleted(trk)) {
			if (draw) {
				DrawNewTrack( trk );
			} else {
				UndrawNewTrack( trk );
			}
		}
	}
	return TRUE;
}


/**
 * Delete unreferenced objects from stream
 *
 * \param stream
 * \param start
 * \param end
 *
 * The current transaction is being recycled:
 * unlink and free any deleted objects from the old transaction
 */
static BOOL_T DeleteInStream( stream_p stream, uintptr_t start, uintptr_t end )
{
	char op;
	track_p trk;
	track_p *ptrk;
	track_t tempTrk;
	int delCount = 0;
	LOG( log_undo, 3, ( "    DeleteInStream( , "SLOG_FMT", "SLOG_FMT" )\n", start,
	                    end ) )
	stream->curr = start;
	while (stream->curr < end ) {
		if (!ReadStream( stream, &op, sizeof op )) {
			return FALSE;
		}
		UASSERT( op == ModifyOp || op == DeleteOp, (long)op );
		LOG( log_undo, 4, ( "     @ " SLOG_FMT " %s\n", stream->curr-1,
		                    op==ModifyOp?"Mod":"Del" ) );
		if (!ReadStream( stream, &trk, sizeof trk ) ||
		    !ReadStream( stream, &tempTrk, sizeof tempTrk )) {
			return FALSE;
		}
		stream->curr += tempTrk.extraSize + EndPtSize(tempTrk.endCnt);
		long Addsize;
		if (!ReadStream( stream, &Addsize, sizeof Addsize )) {
			return FALSE;
		}
		stream->curr += Addsize;
		if (op == DeleteOp) {
			if (recordUndo) { Rprintf( "    Free T%D(%d) @ "SLOG_FMT"\n", trk->index, tempTrk.index, (uintptr_t)trk ); }
			LOG( log_undo, 3, ( "        Free T%d @ "SLOG_FMT"\n", GetTrkIndex(trk),
			                    (uintptr_t)trk ) );
			UASSERT( IsTrackDeleted(trk), GetTrkIndex(trk) );
			trk->index = -1;
			delCount++;
		}

	}
	if (delCount) {
		for (ptrk=&to_first; *ptrk; ) {
			if ((*ptrk)->index == -1) {
				// old track to be discarded: Unlink and Free it
				trk = *ptrk;
				UASSERT( IsTrackDeleted(trk), (uintptr_t)trk );
				*ptrk = trk->next;
				FreeTrack(trk);
			} else {
				ptrk = &(*ptrk)->next;
			}
		}
		to_last = ptrk;
	}
	return TRUE;
}


/**
 * Find undo record for 'trk' and change op from Modify to Delete
 *
 * \param stream
 * \param start
 * \param end
 * \param trk0
 *
 * Note: does not set trk->delete flag
 */
static BOOL_T SetDeleteOpInStream( stream_p stream, uintptr_t start,
                                   uintptr_t end, track_p trk0 )
{
	char op;
	track_p trk;
	track_t tempTrk;
	streamBlocks_p blk;

	LOG( log_undo, 3, ( "        SetDeleteOpInStream T%d @ "SLOG_FMT"\n",
	                    GetTrkIndex(trk0), (uintptr_t)trk0) );
	stream->curr = start;
	while (stream->curr < end) {
		size_t binx = stream->curr/BSTREAM_SIZE;
		binx -= stream->startBInx;
		size_t boff = stream->curr%BSTREAM_SIZE;
		if (!ReadStream( stream, &op, sizeof op )) {
			return FALSE;
		}
		UASSERT( op == ModifyOp || op == DeleteOp, (long)op );
		LOG( log_undo, 4, ( "         @ " SLOG_FMT " %s\n", stream->curr-1,
		                    op==ModifyOp?"Mod":"Del" ) );
		if (!ReadStream( stream, &trk, sizeof trk ) ) {
			return FALSE;
		}
		if (!ReadStream( stream, &tempTrk, sizeof tempTrk )) {
			return FALSE;
		}
		if (trk == trk0) {
			UASSERT( op == ModifyOp, (long)op );
			blk = DYNARR_N( streamBlocks_p, stream->stream_da, binx );
			memcpy( &(*blk)[boff], &DeleteOp, sizeof DeleteOp );
			// Should set .delete flag in stream
			LOG( log_undo, 3, ( "         -> Delete\n") );
			return TRUE;
		}
		stream->curr += tempTrk.extraSize + EndPtSize(tempTrk.endCnt);
		long Addsize;
		if (!ReadStream( stream, &Addsize, sizeof Addsize)) {
			return FALSE;
		}
		stream->curr += Addsize;
	}
	UASSERT( "Cannot find undo record to convert to DeleteOp", 0 );
	return FALSE;
}


static void SetButtons( BOOL_T undoSetting, BOOL_T redoSetting )
{
	static BOOL_T undoButtonEnabled = FALSE;
	static BOOL_T redoButtonEnabled = FALSE;

	if (undoButtonEnabled != undoSetting) {
		wControlActive( (wControl_p)undoB, undoSetting );
		undoButtonEnabled = undoSetting;
	}
	if (redoButtonEnabled != redoSetting) {
		wControlActive( (wControl_p)redoB, redoSetting );
		redoButtonEnabled = redoSetting;
	}
	if (undoSetting) {
		static char undoHelp[STR_SHORT_SIZE];
		sprintf( undoHelp, _("Undo: %s"), undoStack[undoHead].label );
		wTooltipSetText( (wControl_p)undoB, undoHelp );
	} else {
		wTooltipSet((wControl_p)undoB, NULL, "cmdUndo");
	}
	if (redoSetting) {
		int index = undoHead;
		INC_UNDO_INX(index);
		static char redoHelp[STR_SHORT_SIZE];
		sprintf( redoHelp, _("Redo: %s"), undoStack[index].label );
		wTooltipSetText( (wControl_p)redoB, redoHelp );
	} else {
		wTooltipSet((wControl_p)redoB, NULL, "cmdRedo");
	}
}


static track_p * FindParent( track_p trk, int lineNum )
{
	track_p *ptrk;
	ptrk = &to_first;
	while ( 1 ) {
		if ( *ptrk == trk ) {
			return ptrk;
		}
		if (*ptrk == NULL) {
			break;
		}
		ptrk = &(*ptrk)->next;
	}
	UndoFail( "Cannot find trk on list", (uintptr_t)trk, "cundo.c", lineNum );
	return NULL;
}


static int undoIgnoreEmpty = 0;

/**
 * Start an Undo transcation
 *
 * \note Marks the layout as changed (calls SetFileChanged()) as soon as a real, non-empty
 *       transaction begins -- callers that open an undo transaction do not need to call
 *       SetFileChanged() themselves afterward.
 *
 * \param label help text for balloon help
 * \param format logging info
 *
 *
 */
void UndoStart(
        char * label,
        char * format,
        ... )
{
	static char buff[STR_SIZE];
	va_list ap;
	track_p trk, next;
	undoStack_p us, us1;
	int inx;
	int usp;

	if (recordUndo) {
		va_start( ap, format );
		vsprintf( buff, format, ap );
		va_end( ap );
		Rprintf( "Start(%s)[%d] d:%d u:%d us:"SLOG_FMT"\n", buff, undoHead, doCount,
		         undoCount, undoStream.end );
	}

	if ( undoHead >= 0 ) {
		us = &undoStack[undoHead];
		if ( us->modCnt == 0 && us->delCnt == 0 && us->newCnt == 0 ) {
			LOG( log_undo, 1, ( "    noop: %s - %s\n", us->label?us->label:"<>",
			                    label?label:"<>" ) );
			if ( undoIgnoreEmpty ) {
				us->label = label;
				return;
			}
		}
	}

	INC_UNDO_INX(undoHead);
	LOG( log_undo, 1, ( "UndoStart[%d] (%s) d:%d u:%d us:"SLOG_FMT"\n", undoHead,
	                    label, doCount, undoCount, undoStream.end ) )
	us = &undoStack[undoHead];

	SetFileChanged();
	if (doCount == UNDO_STACK_SIZE) {
		if (recordUndo) { Rprintf( "  Wrapped N:%d M:%d D:%d\n", us->newCnt, us->modCnt, us->delCnt ); }
		/* wrapped around stack */
		/* if track saved in undoStream is deleted then really deleted since
		   we can't get it back */
		if (!DeleteInStream( &undoStream, us->undoStart, us->undoEnd )) {
			return;
		}
		/* strip off unused head of stream */
		if (!TrimStream( &undoStream, us->undoEnd )) {
			return;
		}
#ifdef UNDO_DEFER_FREE
		// We keep a list of objects to be freed when this undoStack entry
		// is expired, and then free the objects when they can not be referenced
		// This is tricky
		// Consider
		// - Modify the text field of TextNote
		// - The old text field is added to the deferFree list
		// - Undo which restores the previous version of the text field
		// - Modify the text field again
		// - The old text field is added to the deferFree list again
		// - Later when the UndoStack expires, we delete the old text field twice!
		// This is one example of the issues we can hit
		//
		// So to resolve this issue, we don't free the old text object,
		// but live with the memory leak (old versions of text fields)
		//
		for ( int inx=0; inx < us->deferFree_da.cnt; inx++ ) {
			void * p = DYNARR_N( void*, us->deferFree_da, inx );
			LOG( log_undo, 2, ( "  deferFree free: "SLOG_FMT"\n", p ) );
			MyFree( p );
		}
#endif
		DYNARR_RESET( void*, us->deferFree_da );
	} else if (undoCount != 0) {
		if (recordUndo) { Rprintf( "  Undid N:%d M:%d D:%d\n", us->newCnt, us->modCnt, us->delCnt ); }
		/* reusing an undid entry */
		/* really delete all new tracks since this point */
		for( inx=0,usp = undoHead; inx<undoCount; inx++ ) {
			us1 = &undoStack[usp];
			if (recordUndo) { Rprintf("  U[%d] N:%d\n", usp, us1->newCnt ); }
			for (trk=us1->newTrks; trk; trk=next) {
				if (recordUndo) { Rprintf( "    Free T%d @ "SLOG_FMT"\n", trk->index, (uintptr_t)trk ); }
				// trk->delete may not be TRUE, see SetDeleteOpInStream
				LOG( log_undo, 4, ("    Free T%d @ "SLOG_FMT"\n", trk->index,
				                   (uintptr_t)trk ) );
				next = trk->next;
				FreeTrack( trk );
			}
			INC_UNDO_INX(usp);
		}
		/* strip off unused tail of stream */
		if (!TruncateStream( &undoStream, us->undoStart )) {
			return;
		}
	}
	us->label = label;
	DYNARR_RESET( track_p, us->order_da );
	DYNARR_RESET( track_p, us->redoOrder_da );
	DYNARR_RESET( track_p, us->new_da );
	us->modCnt = 0;
	us->newCnt = 0;
	us->delCnt = 0;
	us->undoStart = us->undoEnd = undoStream.end;
	ClearStream( &redoStream );
	for ( inx=0; inx<UNDO_STACK_SIZE; inx++ ) {
		undoStack[inx].needRedo = TRUE;
		undoStack[inx].oldTail = NULL;
		undoStack[inx].newTail = NULL;
	}
	us->newTrks = NULL;


	undoStack[undoHead].trackCount = trackCount;
	undoCount = 0;
	undoActive = TRUE;
	for (trk=to_first; trk; trk=trk->next ) {
		trk->modified = FALSE;
		trk->new = FALSE;
	}
	if (doCount < UNDO_STACK_SIZE) {
		doCount++;
	}
	SetButtons( TRUE, FALSE );
	if ( undoStartHook ) {
		undoStartHook( undoHead );
	}
}


/**
 * Special free() for embedded objects that should preserved for Undo
 *
 * See BUG 555, 527
 *
 * Scenario:
 * Some track types (compound) contain references (.title) in their extraData
 * which Undo doesn't know about.
 * The caller free's the reference and updates the reference to a new version of the data.
 * The old data is reallocated
 * When we Undo the track, the reference is restored to the old data
 * so the reference (.title) now points to garbage
 *
 * The fix is to not free the old data immediately,
 * but save a reference in UndoStack[].deferFree_da
 * When the UndoStack[] is reused (in UndoStart) we then free the old memory
 * (Since is won't be used any more)
 *
 * This mechanism can be used for other objects which now use StoreTrackData/ReplaceTrackData
 *
 */
void UndoDeferFree( void * p )
{
	undoStack_p us;
	if ( p == NULL ) {
		return;
	}
	if ( undoHead < 0 ) {
		// No step yet, so no step can refer to it
		MyFree( p );
		return;
	}
	us = &undoStack[undoHead];
	DYNARR_APPEND( void*, us->deferFree_da, 10 );
	DYNARR_LAST( void*, us->deferFree_da ) = p;
	LOG( log_undo, 2, ( "  deferFree defer: "SLOG_FMT"\n", p ) );
}

/**
 * Save the track list's order into \a order.
 */
static void SaveOrder( dynArr_t * order )
{
	track_p trk;
	DYNARR_RESET( track_p, *order );
	for ( trk = to_first; trk; trk = trk->next ) {
		DYNARR_APPEND( track_p, *order, 100 );
		DYNARR_LAST( track_p, *order ) = trk;
	}
}


static int ComparePtr( const void * a, const void * b )
{
	uintptr_t pa = (uintptr_t)*(const track_p *)a;
	uintptr_t pb = (uintptr_t)*(const track_p *)b;
	return pa < pb ? -1 : pa > pb ? 1 : 0;
}


/**
 * Relink the track list in the order saved in \a order.
 *
 * Only the tracks on the list now are linked: a track the saved order names
 * may have been freed since (DeleteInStream() when the Undo stack wraps), so
 * a saved pointer is only used once it's found on the list. A track the saved
 * order lacks keeps its place after the others.
 */
static void RestoreOrder( const dynArr_t * order )
{
	static dynArr_t cur_da;		// the list now, in list order
	static dynArr_t sorted_da;	// the same, sorted for lookups
	static dynArr_t linked_da;	// per sorted_da entry: already linked
	track_p trk;
	track_p * found;
	int inx;

	SaveOrder( &cur_da );
	if ( cur_da.cnt == 0 ) {
		return;
	}
	DYNARR_SET( track_p, sorted_da, cur_da.cnt );
	DYNARR_SET( char, linked_da, cur_da.cnt );
	memcpy( sorted_da.ptr, cur_da.ptr, cur_da.cnt * sizeof(track_p) );
	qsort( sorted_da.ptr, sorted_da.cnt, sizeof(track_p), ComparePtr );
	memset( linked_da.ptr, 0, linked_da.cnt );
	to_first = NULL;
	to_last = &to_first;
	// The tracks the saved order names, then any it lacks
	for ( int pass = 0; pass < 2; pass++ ) {
		const dynArr_t * from = pass == 0 ? order : &cur_da;
		for ( inx = 0; inx < from->cnt; inx++ ) {
			trk = DYNARR_N( track_p, *from, inx );
			found = bsearch( &trk, sorted_da.ptr, sorted_da.cnt,
			                 sizeof(track_p), ComparePtr );
			if ( found == NULL ) {
				continue;
			}
			char * linked = &DYNARR_N( char, linked_da,
			                           found - (track_p *)sorted_da.ptr );
			if ( *linked ) {
				continue;
			}
			*linked = 1;
			*to_last = trk;
			to_last = &trk->next;
		}
	}
	*to_last = NULL;
}


/**
 * Record the track list's order for the current Undo step, before the
 * caller reorders the list (Move Objects Above/Below). Undo of the step puts
 * this order back, and Redo the one the step left.
 */
void UndoRecordOrder( void )
{
	if ( !undoActive || undoHead < 0 ) {
		return;
	}
	SaveOrder( &undoStack[undoHead].order_da );
}


/**
 * Record Modify'd track for Undo
 * \param trk
 *
 * If track has not been previously recorded in these Undo transaction
 * or is not 'new' write the track to the undoStream which a ModifyOp flag
 */
BOOL_T UndoModify( track_p trk )
{
	undoStack_p us;

	if ( !undoActive ) { return TRUE; }
	if (trk == NULL) { return TRUE; }
	UASSERT(undoCount==0, undoCount);
	UASSERT(undoHead >= 0, undoHead);
	UASSERT(!IsTrackDeleted(trk), GetTrkIndex(trk));
	if (trk->modified || trk->new) {
		return TRUE;
	}
	LOG( log_undo, 2, ( "    UndoModify( T%d, E%d, X%ld @ "SLOG_FMT"\n", trk->index,
	                    trk->endCnt, trk->extraSize, (uintptr_t)trk ) )
	if ( (GetTrkBits(trk)&TB_CARATTACHED)!=0 ) {
		needAttachTrains = TRUE;
	}
	us = &undoStack[undoHead];
	if (recordUndo) {
		Rprintf( " MOD T%d @ "SLOG_FMT"\n", trk->index, (uintptr_t)trk );
	}
	if (!WriteObject( &undoStream, ModifyOp, trk )) {
		return FALSE;
	}
	us->undoEnd = undoStream.end;
	trk->modified = TRUE;
	us->modCnt++;
	return TRUE;
}


/**
 * Record that the track has been deleted
 *
 * \param trk
 *
 * If the track has been Modified, then update undoStream to change op to DeleteOp
 * If the track is not New, then write the record to the undoSteam with a DeleteOp
 * When this undo transaction is recycled, DeleteOp records will unlinked and freed.
 *
 * Otherwise, we're deleting a New track: remove it from track list and discard it
 */
BOOL_T UndoDelete( track_p trk )
{
	undoStack_p us;
	if ( !undoActive ) { return TRUE; }
	LOG( log_undo, 2, ( "    UndoDelete( T%d, E%d, X%ld @ "SLOG_FMT" )\n",
	                    trk->index, trk->endCnt, trk->extraSize, (uintptr_t)trk ) )
	if ( (GetTrkBits(trk)&TB_CARATTACHED)!=0 ) {
		needAttachTrains = TRUE;
	}
	us = &undoStack[undoHead];
	if (recordUndo) {
		Rprintf( " DEL T%d @ "SLOG_FMT"\n", trk->index, (uintptr_t)trk );
	}
	UASSERT( !IsTrackDeleted(trk), trk->index );
	if ( trk->modified ) {
		if (!SetDeleteOpInStream( &undoStream, us->undoStart, us->undoEnd, trk )) {
			return FALSE;
		}
	} else if ( !trk->new ) {
		LOG( log_undo, 3, ( "        Write DeleteOp object\n" ) );
		if (!WriteObject( &undoStream, DeleteOp, trk )) {
			return FALSE;
		}
		us->undoEnd = undoStream.end;
	} else {
		LOG( log_undo, 3, ( "        Remove New object\n" ) );
		track_p * ptrk;
		if (us->newTrks == trk) {
			us->newTrks = trk->next;
		}
		ptrk = FindParent( trk, __LINE__ );
		if (!ptrk) {
			return FALSE;
		}
		if (trk->next == NULL) {
			UASSERT( to_last == &(*ptrk)->next, (uintptr_t)&(*ptrk)->next );
			to_last = ptrk;
		}
		*ptrk = trk->next;
		for ( int inx = 0; inx < us->new_da.cnt; inx++ ) {
			if ( DYNARR_N( track_p, us->new_da, inx ) == trk ) {
				memmove( &DYNARR_N( track_p, us->new_da, inx ),
				         &DYNARR_N( track_p, us->new_da, inx + 1 ),
				         (us->new_da.cnt - inx - 1) * sizeof(track_p) );
				us->new_da.cnt--;
				break;
			}
		}
		FreeTrack( trk );
		us->newCnt--;
		return TRUE;
	}
	ClrTrkBits( trk, TB_SELECTED );
	trk->deleted = TRUE;
	us->delCnt++;
	return TRUE;
}

/**
 * Record a New track for Undo
 *
 * \param trk
 *
 * New tracks are added to the end of the Track list
 * Save the beginning of New tracks in this Undo transaction in us->newTrks
 */
BOOL_T UndoNew( track_p trk )
{
	undoStack_p us;
	if (!undoActive) {
		return TRUE;
	}

	LOG( log_undo, 2, ( "    UndoNew( T%d @ "SLOG_FMT")\n", trk->index,
	                    (uintptr_t)trk ) )

	if (recordUndo) {
		Rprintf( " NEW T%d @"SLOG_FMT"\n", trk->index, (uintptr_t)trk );
	}
	UASSERT(undoCount==0, undoCount);
	UASSERT(undoHead >= 0, undoHead);
	us = &undoStack[undoHead];
	trk->new = TRUE;
	if (us->newTrks == NULL) {
		us->newTrks = trk;
	}
	us->newCnt++;
	DYNARR_APPEND( track_p, us->new_da, 10 );
	DYNARR_LAST( track_p, us->new_da ) = trk;

	return TRUE;
}


/**
 * End of a Undo transaction
 */
void UndoEnd( void )
{
	if (recordUndo) { Rprintf( "End[%d] d:%d\n", undoHead, doCount ); }
	/*undoActive = FALSE;*/
	if ( needAttachTrains ) {
		AttachTrains();
		needAttachTrains = FALSE;
	}
	UpdateBlockEnds();
	UpdateSwitchMotorBoxes();
	UpdateAllElevations();
}


/**
 * Reset the Undo state
 */
void UndoClear( void )
{
	int inx;
	LOG( log_undo, 2, ( "    UndoClear()\n" ) )
	undoActive = FALSE;
	undoHead = -1;
	undoCount = 0;
	doCount = 0;
	ClearStream( &undoStream );
	ClearStream( &redoStream );
	for (inx=0; inx<UNDO_STACK_SIZE; inx++) {
		undoStack_p us = &undoStack[inx];
		us->undoStart = us->undoEnd = 0;
		DYNARR_INIT( void*, us->deferFree_da );
		DYNARR_FREE( track_p, us->order_da );
		DYNARR_FREE( track_p, us->redoOrder_da );
		DYNARR_FREE( track_p, us->new_da );
	}
	SetButtons( FALSE, FALSE );
}


EXPORT wBool_t undoStatus = TRUE;


/**
 * Take the new tracks of step \a us off the track list, for Undo.
 *
 * They're usually the list's tail, which is then cut where the first of them
 * is. If other tracks follow them (added with Undo suspended), only the new
 * tracks are unlinked, and chained in creation order for Redo and for
 * UndoStart(), which frees them once the step can't be redone.
 *
 * \return FALSE if us->newTrks isn't on the list (UndoFail() was called)
 */
static BOOL_T UnlinkNewTracks( undoStack_p us )
{
	track_p trk;
	track_p * ptrk;
	int cnt = 0;

	us->oldTail = FindParent( us->newTrks, __LINE__ );
	if ( !us->oldTail ) {
		return FALSE;
	}
	for ( trk = *us->oldTail; trk; trk = trk->next ) {
		cnt++;
	}
	if ( cnt == us->newCnt ) {
		us->newTail = to_last;
		to_last = us->oldTail;
		*to_last = NULL;
		return TRUE;
	}
	LOG( log_undo, 1,
	     ( "    UnlinkNewTracks: %d tracks after the first new one, %d new\n",
	       cnt, us->newCnt ) );
	UASSERT( us->new_da.cnt == us->newCnt, us->new_da.cnt );
	for ( int inx = 0; inx < us->new_da.cnt; inx++ ) {
		track_p newTrk = DYNARR_N( track_p, us->new_da, inx );
		ptrk = FindParent( newTrk, __LINE__ );
		if ( !ptrk ) {
			return FALSE;
		}
		*ptrk = newTrk->next;
	}
	for ( ptrk = &to_first; *ptrk; ptrk = &(*ptrk)->next )
		;
	to_last = ptrk;
	us->oldTail = to_last;
	ptrk = &us->newTrks;
	for ( int inx = 0; inx < us->new_da.cnt; inx++ ) {
		*ptrk = DYNARR_N( track_p, us->new_da, inx );
		ptrk = &(*ptrk)->next;
	}
	*ptrk = NULL;
	us->newTail = ptrk;
	return TRUE;
}

/**
 * Undo the last transaction
 *
 * Move any New tracks from the end of the Track list
 * Cut the Track list at us->newTrks
 * Read Modified/Deleted tracks from undoSteam
 * Cleanup: redraw, update elevs, cars, counts, ...
 */
void UndoUndo( void * unused )
{
	undoStatus = FALSE;
	undoStack_p us;
	track_p trk;
	wIndex_t oldCount;
	BOOL_T redrawAll;

	if (doCount <= 0) {
		ErrorMessage( MSG_NO_UNDO );
		return;
	}

	ConfirmReset( FALSE );
	wDrawDelayUpdate( mainD.d, TRUE );
	us = &undoStack[undoHead];
	LOG( log_undo, 1, ( "    UndoUndo[%d] d:%d u:%d N:%d M:%d D:%d %s\n", undoHead,
	                    doCount, undoCount, us->newCnt, us->modCnt, us->delCnt,
	                    us->needRedo?"Redo":"" ) )
	if (recordUndo) { Rprintf( "Undo[%d] d:%d u:%d N:%d M:%d D:%d\n", undoHead, doCount, undoCount, us->newCnt, us->modCnt, us->delCnt ); }

	//redrawAll = (us->newCnt+us->modCnt) > incrementalDrawLimit;
	redrawAll = TRUE;
	// cppcheck-suppress knownConditionTrueFalse
	// Incremental redraw is deliberately disabled above (hardcoded TRUE);
	// this always does a full redraw instead. Not a bug, just an
	// optimization currently switched off.
	if (!redrawAll) {
		for (trk=us->newTrks; trk; trk=trk->next ) {
			UndrawNewTrack( trk );
		}
		RedrawInStream( &undoStream, us->undoStart, us->undoEnd, FALSE );
	}

	if (us->needRedo) {
		us->redoStart = us->redoEnd = redoStream.end;
	}
	if ( us->order_da.cnt > 0 ) {
		// Reordered the list (Move Objects Above/Below): keep the order it
		// left for Redo, and put the one before it back, which also makes
		// the step's new tracks the tail again
		SaveOrder( &us->redoOrder_da );
		RestoreOrder( &us->order_da );
	}
	if ( !UnlinkNewTracks( us ) ) {
		return;
	}
	needAttachTrains = FALSE;
	undoStream.curr = us->undoStart;
	while ( undoStream.curr < us->undoEnd ) {
		if (!ReadObject( &undoStream, us->needRedo )) {
			return;
		}
	}
	if (us->needRedo) {
		us->redoEnd = redoStream.end;
	}
	us->needRedo = FALSE;

	if ( needAttachTrains ) {
		AttachTrains();
		needAttachTrains = FALSE;
	}
	UpdateBlockEnds();
	UpdateSwitchMotorBoxes();
	UpdateAllElevations();
	if (!redrawAll) {
		RedrawInStream( &undoStream, us->undoStart, us->undoEnd, TRUE );
	} else {
		DoRedraw();
	}

	oldCount = trackCount;
	trackCount = us->trackCount;
	us->trackCount = oldCount;

	doCount--;
	undoCount++;
	DEC_UNDO_INX( undoHead );
	AuditTracks( "undoUndo" );
	SelectRecount();
	SetButtons( doCount>0, TRUE );

	wDrawDelayUpdate( mainD.d, FALSE );
	undoStatus = TRUE;
	return;
}


/**
 * Undo and last Undo op
 *
 * Attach the New tracks to the end of the Track list
 * Read Modified/Deleted object from redoStream
 * Cleanup: redraw, update elevs, cars, counts, ...
 */
void UndoRedo( void * unused )
{
	undoStatus = FALSE;
	undoStack_p us;
	wIndex_t oldCount;
	BOOL_T redrawAll;
	track_p trk;

	if (undoCount <= 0) {
		ErrorMessage( MSG_NO_REDO );
		return;
	}

	ConfirmReset( FALSE );
	wDrawDelayUpdate( mainD.d, TRUE );
	INC_UNDO_INX( undoHead );
	us = &undoStack[undoHead];
	LOG( log_undo, 1, ( "    UndoRedo[%d] d:%d u:%d N:%d M:%d D:%d\n", undoHead,
	                    doCount, undoCount, us->newCnt, us->modCnt, us->delCnt ) )
	if (recordUndo) { Rprintf( "Redo[%d] d:%d u:%d N:%d M:%d D:%d\n", undoHead, doCount, undoCount, us->newCnt, us->modCnt, us->delCnt ); }

	//redrawAll = (us->newCnt+us->modCnt) > incrementalDrawLimit;
	redrawAll = TRUE;
	// cppcheck-suppress knownConditionTrueFalse
	// Incremental redraw is deliberately disabled above (hardcoded TRUE);
	// this always does a full redraw instead. Not a bug, just an
	// optimization currently switched off.
	if (!redrawAll) {
		RedrawInStream( &redoStream, us->redoStart, us->redoEnd, FALSE );
	}

	UASSERT2( us->newTail != NULL, (uintptr_t)us->newTail );
	if ( us->newTrks != NULL ) {
		*to_last = us->newTrks;
		to_last = us->newTail;
	}
	UASSERT2( (*to_last) == NULL, (uintptr_t)*to_last );
	if ( us->order_da.cnt > 0 ) {
		RestoreOrder( &us->redoOrder_da );
	}
	RenumberTracks();

	needAttachTrains = FALSE;
	redoStream.curr = us->redoStart;
	while ( redoStream.curr < us->redoEnd ) {
		if (!ReadObject( &redoStream, FALSE )) {
			return;
		}
	}

	if ( needAttachTrains ) {
		AttachTrains();
		needAttachTrains = FALSE;
	}
	UpdateBlockEnds();
	UpdateSwitchMotorBoxes();
	UpdateAllElevations();
	if (!redrawAll) {
		for (trk=us->newTrks; trk; trk=trk->next ) {
			DrawNewTrack( trk );
		}
		RedrawInStream( &redoStream, us->redoStart, us->redoEnd, TRUE );
	} else {
		DoRedraw();
	}

	oldCount = trackCount;
	trackCount = us->trackCount;
	us->trackCount = oldCount;

	undoCount--;
	doCount++;

	AuditTracks( "undoRedo" );
	SelectRecount();
	SetButtons( TRUE, undoCount>0 );

	wDrawDelayUpdate( mainD.d, FALSE );
	undoStatus = TRUE;
	return;
}


void InitCmdUndo( void )
{
	log_undo = LogFindIndex( "undo" );
	InitUndoStream();
}
