/** \file cturnout.c
 * Turnout object handling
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

#include "common.h"
#include "ccurve.h"
#include "tbezier.h"
#include "tcornu.h"
#include "cjoin.h"
#include "compound.h"
#include "cstraigh.h"
#include "cundo.h"
#include "custom.h"
#include "fileio.h"
#include "icons.h"
#include "layout.h"
#include "form.h"
#include "cselect.h"
#include "include/paramfile.h"
#include "track.h"
#include "trkendpt.h"
#include "common-ui.h"

EXPORT TRKTYP_T T_TURNOUT = -1;

#define TURNOUTCMD

#define MIN_TURNOUT_SEG_CONNECT_DIST		(0.1)

EXPORT dynArr_t turnoutInfo_da;

EXPORT turnoutInfo_t* curTurnout = NULL;
EXPORT long curTurnoutEp = 0;
//static int curTurnoutInx = -1;

/** @logcmd @showrefby `turnout=n` `cturnout.c` */
static int log_turnout = 0;
/** @logcmd @showrefby `traverseTurnout=n` `cturnout.c` */
static int log_traverseTurnout = 0;
/** @logcmd @showrefby `suppresscheckpaths=n` `cturnout.c` */
static int log_suppressCheckPaths = 0;
/** @logcmd @showrefby `splitturnout=n` `cturnout.c` */
static int log_splitturnout = 0;

static wMenu_p turnoutPopupM;

#ifdef TURNOUTCMD
static drawCmd_t turnoutD = {
	NULL,
	&screenDrawFuncs,
	0,
	1.0,
	0.0,
	{0.0,0.0}, {0.0,0.0},
	Pix2CoOrd, CoOrd2Pix
};

static wIndex_t turnoutCmdInx = -1;
static wIndex_t turnoutHotBarCmdInx = -1;
static void CancelPlacementFromFile(int fileIndex);
static void TurnoutPlacementChange(long changes);
static void TurnoutChangeList(long changes);
/** TRUE while TurnoutChange() rebuilds the list */
static BOOL_T listFromCode = FALSE;
static wIndex_t turnoutInx;
static long hideTurnoutWindow;
static void RedrawTurnout( wControl_p d, void * context, wWinPix_t x,
                           wWinPix_t y );
static void SelTurnoutEndPt(wIndex_t, coOrd);
static void HilightEndPt(void);

static wWinPix_t turnoutListWidths[] = { 80, 80, 220 };
static paramListData_t listData = { 13, 400, 3, turnoutListWidths, NULL };
static paramDrawData_t turnoutDrawData = { 490, 200, RedrawTurnout, SelTurnoutEndPt, &turnoutD };

static paramData_t turnoutPLs[] = {
#define I_LIST		(0)
#define turnoutListL    (turnoutPLs[I_LIST].control)
	{   PD_LIST, &turnoutInx, "list", PDO_NOPREF, &listData, NULL, BL_DUP },
#define I_DRAW		(1)
#define turnoutDrawD    (turnoutPLs[I_DRAW].control)
	{   PD_DRAW, NULL, "canvas", PDO_NOPSHUPD | PDO_DLGUNDERCMDBUTT, &turnoutDrawData, NULL, 0 },
#define I_HIDE		(2)
#define turnoutHideT    (turnoutPLs[I_HIDE].control)
	{   PD_TOGGLE, &hideTurnoutWindow, "hide", PDO_DLGCMDBUTTON, NULL, NULL, BC_NOBORDER }
};
static paramGroup_t turnoutPG = { "turnout", PGO_FULLDIALOGFROMBUILDER|PGO_LAYOUT_CLOSE, turnoutPLs, COUNT( turnoutPLs ) };
#endif


/****************************************
 *
 * TURNOUT LIST MANAGEMENT
 *
 */


EXPORT turnoutInfo_t* CreateNewTurnout(
        const char* scale,
        const char* title,
        wIndex_t segCnt,
        trkSeg_p segData,
        PATHPTR_T paths,
        EPINX_T endPtCnt,
        trkEndPt_p endPts,
        wBool_t updateList,
        long options)
{
	turnoutInfo_t* to;
	long changes = 0;
	trkSeg_p oldSegs = NULL;
	wIndex_t oldSegCnt = 0;
	trkEndPt_p oldEndPt = NULL;
	PATHPTR_T oldPaths = NULL;
	char* oldLabel = NULL;

	to = FindCompound(FIND_TURNOUT, scale, title);
	if (to == NULL) {
		DYNARR_APPEND(turnoutInfo_t*, turnoutInfo_da, 10);
		to = (turnoutInfo_t*)MyMalloc(sizeof * to);
		turnoutInfo(turnoutInfo_da.cnt - 1) = to;
		to->title = MyStrdup(title);
		to->scaleInx = LookupScale(scale);
		changes = CHANGE_PARAMS;
	} else {
		// This replaces a definition of the same title. Its contents are
		// freed once the new ones are copied, as they may come from it
		// (CopyNonTracks() in the turnout designer)
		oldSegCnt = to->segCnt;
		oldSegs = to->segs;
		oldEndPt = to->endPt;
		oldPaths = to->paths;
		if (to->paramFileIndex == PARAM_CUSTOM) {
			oldLabel = to->contentsLabel;
		}
	}
	to->segCnt = segCnt;
	trkSeg_p seg_p;
	to->segs = (trkSeg_p)memdup(segData, (sizeof(*segData) * segCnt));
	seg_p = to->segs;
	for (int i = 0; i < segCnt; i++) {
		DYNARR_INIT( trackSeg_t, seg_p[i].bezSegs );
	}
	CopyPoly(to->segs, segCnt);
	FixUpBezierSegs(to->segs, to->segCnt);
	GetSegBounds(zero, 0.0, segCnt, to->segs, &to->orig, &to->size);
	to->endCnt = endPtCnt;
	to->endPt = (trkEndPt_p)memdup(endPts, EndPtSize(to->endCnt));

	if (options & COMPOUND_OPTION_PATH_OVERRIDE) {
		to->pathOverRide = TRUE;
	}
	if (options & COMPOUND_OPTION_PATH_NOCOMBINE) {
		to->pathNoCombine = TRUE;
	}
	SetParamPaths( to, paths );
	to->paramFileIndex = curParamFileIndex;
	if (curParamFileIndex == PARAM_CUSTOM) {
		to->contentsLabel = MyStrdup(_("Custom Turnouts"));
	} else {
		to->contentsLabel = curSubContents;
	}
	FreeFilledDraw(oldSegCnt, oldSegs);
	MyFree(oldSegs);
	MyFree(oldEndPt);
	MyFree(oldPaths);
	MyFree(oldLabel);
#ifdef TURNOUTCMD
	if (updateList && turnoutListL != NULL) {
		FormatCompoundTitle(LABEL_TABBED | LABEL_MANUF | LABEL_PARTNO | LABEL_DESCR,
		                    CAST_AWAY_CONST title);
		if (message[0] != '\0') {
			wListAddValue(turnoutListL, message, NULL, to);
		}
	}
#endif

	to->barScale = curBarScale > 0 ? curBarScale : -1;
	to->special = TOnormal;
	if (updateList && changes) {
		DoChangeNotification(changes);
	}
	return to;
}

/**
 * Delete a turnout parameter from the list and free the related memory
 *
 * \param[in] toInfo turnout definition to be deleted
 *
 * \returns True if it succeeds
 */

BOOL_T
DeleteTurnout(void* toInfo)
{
	turnoutInfo_t* to = (turnoutInfo_t*)toInfo;
	MyFree(to->title);
	FreeFilledDraw(to->segCnt, to->segs);
	MyFree(to->segs);
	MyFree(to->endPt);
	MyFree(to->paths);
	if (to->special) {
		switch (to->special) {
		case TOadjustable:
		default:;
		}
	}

	MyFree(to);
	return(TRUE);
}

/**
 * Delete all turnout definitions that came from a specific parameter file.
 * Due to the way the definitions are loaded from file it is safe to
 * assume that they form a contiguous block in the array.
 *
 * \param[in] fileIndex parameter file
 */

void
DeleteTurnoutParams(int fileIndex)
{
	int inx = 0;
	int startInx = -1;
	int cnt = 0;

	CancelPlacementFromFile(fileIndex);

	// go to the start of the block
	while (inx < turnoutInfo_da.cnt &&
	       turnoutInfo(inx)->paramFileIndex != fileIndex) {
		startInx = inx++;
	}

	// delete them
	for (; inx < turnoutInfo_da.cnt &&
	     turnoutInfo(inx)->paramFileIndex == fileIndex; inx++) {
		turnoutInfo_t* to = turnoutInfo(inx);
		if (to->paramFileIndex == fileIndex) {
			if ( to == curTurnout ) {
				curTurnout = NULL;
			}
			DeleteTurnout(to);
			cnt++;
		}
	}

	// copy down the rest of the list to fill the gap
	startInx++;
	while (inx < turnoutInfo_da.cnt) {
		turnoutInfo(startInx++) = turnoutInfo(inx++);
	}

	// and reduce the actual number
	turnoutInfo_da.cnt -= cnt;
}

/**
 * Check to find out to what extent the contents of the parameter file can be used with
 * the current layout scale / gauge.
 *
 * If parameter scale == layout and parameter gauge == layout we have an exact fit.
 * If parameter gauge == layout we have compatible track.
 * OO, O and N scales are special cased. If the layout is in OO scale track in HO is considered
 * an exact fit in spite of scale differences.
 *
 * \param paramFileIndex
 * \param scaleIndex
 * \return enum paraFileState
 */

enum paramFileState
GetTrackCompatibility(int paramFileIndex, SCALEINX_T scaleIndex) {
	int i;
	enum paramFileState ret = PARAMFILE_NOTUSABLE;
//	DIST_T gauge = GetScaleTrackGauge(scaleIndex);

	if (!IsParamValid(paramFileIndex))
	{
		return(PARAMFILE_UNLOADED);
	}

	// loop over all parameter entries or until a exact fit is found
	for (i = 0; i < turnoutInfo_da.cnt && ret < PARAMFILE_FIT; i++)
	{
		const turnoutInfo_t* to = turnoutInfo(i);
		if (to->paramFileIndex == paramFileIndex) {
			SCALE_FIT_T fit = CompatibleScale(FIT_TURNOUT, to->scaleInx, scaleIndex);
			if (fit == FIT_EXACT) {
				ret = PARAMFILE_FIT;
				break;
			} else if (fit == FIT_COMPATIBLE) {
				ret = PARAMFILE_COMPATIBLE;
			}
		}
	}
	return(ret);
}

/**
 * Check Paths verifies that each track segment is on at least one path.
 * It will assume new-P or old-P order is possible and does not change it.
 *
 * \param segCnt
 * \param segs
 * \param paths
 * \param sTitle
 *
 * \returns -1 if a track segment is not on a path
 */
EXPORT wIndex_t CheckPaths(
        wIndex_t segCnt,
        trkSeg_p segs,
        PATHPTR_T paths,
        char * sTitle )
{
	if ((segCnt == 0) || !segs) { return -1; }
	if (!paths) { return -1; }
	int pc, ps;
	PATHPTR_T pp = 0;

	int segInx[2], segEp[2];
//	int segTrkLast = -1;

	// Check that each track segment is on at least one path
	// Note - In new-P the tracks may be preceded by draws (or interspersed by them)
	int suppressCheckPaths = log_suppressCheckPaths > 0 ? logTable(
	                                 log_suppressCheckPaths).level : 0;
	if (suppressCheckPaths == 0) {
		for (int inx = 0; inx < segCnt; inx++) {
			if (IsSegTrack(&segs[inx])) {
				if ( inx > MAX_PATH_SEGS ) {
					InputError(_("Too many segments %d in Turnout definition %s"), FALSE, inx + 1,
					           PutTitle(sTitle));
					return -1;
				}
				PATHPTR_T cp = paths;
				while (*cp) {
					// 0-9 are x00 to x09 or the negative equivalent (backwards)
					// Pathlist is: Path00Path000
					// Path is: NAME01203400
					for (; *cp; cp++);  //Skip Name
					cp++; //Skip 0 after name
					// check each path component
					for (; cp[0]
					     || cp[1]; cp++) {  //keeps going even if there are two or more parts
						if (!cp[0]) { continue; }   //ignore the 0 between parts of the same PATH!!
						GetSegInxEP(cp[0], &segInx[0],
						            &segEp[0]); //GetSegInxEP subtracts one to match inx
						if (segInx[0] == inx) { break; }  //Found it!
					}
					if (*cp) {	// we broke early
						break;        // get out - we found it
					}
					cp++;
					cp++;  // Go to next path - past two 0s
				}
				if (!*cp) {	// we looked through all the paths and didn't find it
//					InputError("Track segment %d not on Path", FALSE, inx + 1);
					NoticeMessage(MSG_SEGMENT_NOT_ON_PATH, _("OK"), NULL, inx + 1,
					              PutTitle(sTitle));
					return -1;;
				}
			}
		}
	}

	for (pc = 0, pp = paths; *pp; pp += 2, pc++) {
		for (ps = 0, pp += strlen((char*)pp) + 1; pp[0] != 0
		     || pp[1] != 0; pp++, ps++) {
			if (pp[0] != 0 && ps == 0) {  // First or only one
			}
			if (pp[0] != 0 && pp[1] != 0) {
				/* check connectivity */
				DIST_T d;
				GetSegInxEP(pp[0], &segInx[0], &segEp[0]);
				GetSegInxEP(pp[1], &segInx[1], &segEp[1]);
				if (!IsSegTrack(&segs[segInx[0]])) {
					InputError(_("CheckPath: Turnout path[%d] %d is not a track segment"),
					           FALSE, pc, pp[0]);
					return -1;
				}
				if (!IsSegTrack(&segs[segInx[1]])) {
					InputError(_("CheckPath: Turnout path[%d] %d is not a track segment"),
					           FALSE, pc, pp[1]);
					return -1;
				}
				coOrd p0 = GetSegEndPt(&segs[segInx[0]], 1 - segEp[0], FALSE, NULL);
				coOrd p1 = GetSegEndPt(&segs[segInx[1]], segEp[1], FALSE, NULL);
				d = FindDistance(p0, p1);
				if (d > MIN_TURNOUT_SEG_CONNECT_DIST) {
					InputError(
					        _("CheckPath: Turnout path[%d] %d-%d not connected: %0.3f P0(%f,%f) P1(%f,%f)"),
					        FALSE, pc, pp[0], pp[1], d, p0.x, p0.y, p1.x, p1.y);
					return -1;
				}
			}

		}
	}
	return (wIndex_t)(pp - paths + 1);
}


static BOOL_T ReadTurnoutParam(
        char* firstLine)
{
	char scale[10];
	char* title;
	turnoutInfo_t* to;
	PATHPTR_T cp;
	long options = 0;

	if (!GetArgs(firstLine + 8, "s9qc", scale, &title, &cp)) {
		return FALSE;
	}
	if (cp != NULL)
		if (!GetArgs((char*)cp, "l", &options)) {
			return FALSE;
		}
	TempEndPtsReset();
	pathCnt = 0;
	dynArr_t segs_da;
	DYNARR_INIT(trkSeg_t, segs_da);
	if (!ReadSegs(&segs_da)) {
		MyFree(title);
		return FALSE;
	}
	PATHPTR_T pPaths = NULL;
	if ( pathPtr && pathPtr[0] && pathCnt > 0 ) {
		pPaths = pathPtr;
	}
	CheckPaths( segs_da.cnt, segs_da.ptr, pPaths, title );
	to = CreateNewTurnout(scale, title, segs_da.cnt, segs_da.ptr,
	                      pPaths, TempEndPtsCount(), TempEndPt(0), FALSE, options );
	// The turnout has its own copies of the points and text ReadSegs() read
	CleanSegs(&segs_da);
	MyFree(title);
	if (to == NULL) {
		return FALSE;
	}
	if (tempSpecial[0] != '\0') {
		if (strncmp(tempSpecial, ADJUSTABLE, strlen(ADJUSTABLE)) == 0) {
			to->special = TOadjustable;
			if (!GetArgs(tempSpecial + strlen(ADJUSTABLE), "ff",
			             &to->u.adjustable.minD, &to->u.adjustable.maxD)) {
				return FALSE;
			}
		} else {
			InputError(_("Unknown special case"), TRUE);
			return FALSE;
		}
	}
	if (tempCustom[0] != '\0') {
		to->customInfo = MyStrdup(tempCustom);
	}
	return TRUE;
}


/**
 * Whether a turnout definition can be offered for a scale: its parameter
 * file is loaded, it wasn't deleted (Custom Management leaves no segments),
 * and it fits the scale. The Add Fixed-Track list shows just these.
 *
 * \param to IN the definition
 * \param scale IN the scale
 * \return TRUE if it can be used
 */
static BOOL_T TurnoutUsable(turnoutInfo_t* to, SCALEINX_T scale)
{
	return IsParamValid(to->paramFileIndex) &&
	       to->segCnt > 0 &&
	       FIT_NONE != CompatibleScale(FIT_TURNOUT, to->scaleInx, scale);
}

EXPORT turnoutInfo_t* TurnoutAdd(long mode, SCALEINX_T scale, wControl_p list,
                                 coOrd* maxDim, EPINX_T epCnt)
{
	wIndex_t inx;
	turnoutInfo_t* to, * to1 = NULL;
	turnoutInx = 0;
	for (inx = 0; inx < turnoutInfo_da.cnt; inx++) {
		to = turnoutInfo(inx);
		if (TurnoutUsable(to, scale) &&
		    (epCnt <= 0 || epCnt == to->endCnt)) {
			if (to1 == NULL) {
				to1 = to;
			}
			if (to == curTurnout) {
				to1 = to;
				turnoutInx = wListGetCount(list);
			}
			FormatCompoundTitle(mode, to->title);
			if (message[0] != '\0') {
				wListAddValue(list, message, NULL, to);
				if (maxDim) {
					if (to->size.x > maxDim->x) {
						maxDim->x = to->size.x;
					}
					if (to->size.y > maxDim->y) {
						maxDim->y = to->size.y;
					}
				}
			}
		}
	}
	return to1;
}

/****************************************
 *
 * Adjustable Track Support
 *
 */


static void ChangeAdjustableEndPt(
        track_p trk,
        EPINX_T ep,
        DIST_T d)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	coOrd pos;
	trkSeg_p segPtr;
	ANGLE_T angle = GetTrkEndAngle(trk, ep);
	Translate(&pos, GetTrkEndPos(trk, 1 - ep), angle, d);
	UndoModify(trk);
	SetTrkEndPoint(trk, ep, pos, angle);
	if (ep == 0) {
		xx->orig = pos;
	}
	for (segPtr = xx->segs; segPtr < &xx->segs[xx->segCnt]; segPtr++) {
		switch (segPtr->type) {
		case SEG_STRLIN:
		case SEG_STRTRK:
			segPtr->u.l.pos[1].x = d;
			break;
		default:
			;
		}
	}
	ComputeBoundingBox(trk);
	DrawNewTrack(trk);
}


EXPORT BOOL_T ConnectAdjustableTracks(
        track_p trk1,
        EPINX_T ep1,
        track_p trk2,
        EPINX_T ep2)
{
	struct extraDataCompound_t* xx1;
	struct extraDataCompound_t* xx2;
	BOOL_T adj1, adj2;
	coOrd p1, p2;
	ANGLE_T a, a1, a2;
	DIST_T d, maxD;
	BOOL_T rc;
	coOrd off;
	DIST_T beyond;

	if ((GetTrkType(trk1) != T_TURNOUT) && (GetTrkType(trk2) != T_TURNOUT)) { return FALSE; }

	adj1 = adj2 = FALSE;

	if (GetTrkType(trk1) == T_TURNOUT) {
		xx1 = GET_EXTRA_DATA(trk1, T_TURNOUT, extraDataCompound_t);
		if (xx1->special == TOadjustable) {
			adj1 = TRUE;
		}
	}
	if (GetTrkType(trk2) == T_TURNOUT) {
		xx2 = GET_EXTRA_DATA(trk2, T_TURNOUT, extraDataCompound_t);
		if (xx2->special == TOadjustable) {
			adj2 = TRUE;
		}
	}
	if (adj1 == FALSE && adj2 == FALSE) {
		return FALSE;
	}
	a1 = GetTrkEndAngle(trk1, ep1);
	a2 = GetTrkEndAngle(trk2, ep2);
	a = NormalizeAngle(a1 - a2 + 180.0 + connectAngle / 2.0);
	if (a > connectAngle) {
		return FALSE;
	}
	UndoStart(_("Connect Adjustable Tracks"), "changeAdjustableEndPt");
	maxD = 0.0;
	if (adj1) {
		p1 = GetTrkEndPos(trk1, 1 - ep1);
		Translate(&p1, p1, a1, xx1->u.adjustable.minD);
		maxD += xx1->u.adjustable.maxD - xx1->u.adjustable.minD;
	} else {
		p1 = GetTrkEndPos(trk1, ep1);
	}
	if (adj2) {
		p2 = GetTrkEndPos(trk2, 1 - ep2);
		Translate(&p2, p2, a2, xx2->u.adjustable.minD);
		maxD += xx2->u.adjustable.maxD - xx2->u.adjustable.minD;
	} else {
		p2 = GetTrkEndPos(trk2, ep2);
	}
	d = FindDistance(p1, p2);
	rc = TRUE;
	if (d > maxD) {
		d = maxD;
		rc = FALSE;
	}
	FindPos(&off, &beyond, p1, p2, a1, DIST_INF);
	if (fabs(off.y) > connectDistance) {
		rc = FALSE;
	}
	if (adj1) {
		UndrawNewTrack(trk1);
		DIST_T d1 = d * (xx1->u.adjustable.maxD - xx1->u.adjustable.minD) / maxD +
		            xx1->u.adjustable.minD;
		ChangeAdjustableEndPt(trk1, ep1, d1);
	}
	if (adj2) {
		UndrawNewTrack(trk2);
		DIST_T d2 = d * (xx2->u.adjustable.maxD - xx2->u.adjustable.minD) / maxD +
		            xx2->u.adjustable.minD;
		ChangeAdjustableEndPt(trk2, ep2, d2);
	}
	if (rc) {
		DrawEndPt(&mainD, trk1, ep1, wDrawColorWhite);
		DrawEndPt(&mainD, trk2, ep2, wDrawColorWhite);
		ConnectTracks(trk1, ep1, trk2, ep2);
		DrawEndPt(&mainD, trk1, ep1, wDrawColorBlack);
		DrawEndPt(&mainD, trk2, ep2, wDrawColorBlack);
	}
	return rc;
}

/****************************************
 *
 * HAND LAID TURNOUTS
 *
 */

track_p NewHandLaidTurnout(
        coOrd p0,
        ANGLE_T a0,
        coOrd p1,
        ANGLE_T a1,
        coOrd p2,
        ANGLE_T a2,
        ANGLE_T frogA)
{
	track_p trk;
	struct extraDataCompound_t* xx;
	trkSeg_t segs[2];
	// Only type, color and positions are set below, and lineWidth gets saved
	memset(segs, 0, sizeof segs);
	sprintf(message, "\tHand Laid Turnout, Angle=%0.1f\t", frogA);
	TempEndPtsSet( 3 );
	SetEndPt( TempEndPt(0), p0, a0 );
	SetEndPt( TempEndPt(1), p1, a1 );
	SetEndPt( TempEndPt(2), p2, a2 );
	Rotate(&p1, p0, -a0);
	p1.x -= p0.x;
	p1.y -= p0.y;
	segs[0].type = SEG_STRTRK;
	segs[0].color = wDrawColorBlack;
	segs[0].u.l.pos[0] = zero;
	segs[0].u.l.pos[1] = p1;
	Rotate(&p2, p0, -a0);
	p2.x -= p0.x;
	p2.y -= p0.y;
	segs[1].type = SEG_STRTRK;
	segs[1].color = wDrawColorBlack;
	segs[1].u.l.pos[0] = zero;
	segs[1].u.l.pos[1] = p2;
	trk = NewCompound(T_TURNOUT, 0, p0, a0, message, 3, TempEndPt(0),
	                  (PATHPTR_T)"Normal\0\1\0\0Reverse\0\2\0\0\0", 2, segs);
	xx = GET_EXTRA_DATA(trk, T_TURNOUT, extraDataCompound_t);
	xx->handlaid = TRUE;

	return trk;
}

/****************************************
 *
 * GENERIC FUNCTIONS
 *
 */

static coOrd MapPathPos(
        struct extraDataCompound_t* xx,
        signed char segInx,
        EPINX_T ep)
{
	trkSeg_p segPtr;
	coOrd pos;

	if (segInx < 0) {
		segInx = -segInx;
		ep = 1 - ep;
	}

	segPtr = xx->segs + (segInx - 1);
	if (!IsSegTrack(segPtr)) {
		fprintf(stderr, "mapPathPos: bad segInx: %d\n", segInx);
		return zero;
	}
	pos = GetSegEndPt(segPtr, ep, FALSE, NULL);
	REORIGIN1(pos, xx->angle, xx->orig);
	return pos;

}

static trkSeg_p MapPathSeg(
        const struct extraDataCompound_t* xx,
        signed char segInx)
{

	if (segInx < 0) {
		segInx = -segInx;
	}
	return xx->segs + (segInx - 1);
}


static BOOL_T ReadTurnout(
        char* line)
{
	if (!ReadCompound(line + 8, T_TURNOUT)) {
		return FALSE;
	}
	return TRUE;
}


static ANGLE_T GetAngleTurnout(
        track_p trk,
        coOrd pos,
        EPINX_T* ep0,
        EPINX_T* ep1)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	wIndex_t segCnt, segInx;

	if (ep0 && ep1) {
		*ep0 = *ep1 = PickEndPoint(pos, trk);
	}
	coOrd pos0 = pos;
	double dd = DIST_INF;
	int found = -1;
	//Cope with tracks not being first
	for (segCnt = 0; segCnt < xx->segCnt; segCnt++) {
		if (IsSegTrack(&xx->segs[segCnt])) {
			double d = DistanceSegs(xx->orig, xx->angle, 1, &xx->segs[segCnt], &pos0, NULL);
			if (d < dd) {
				dd = d;
				found = segCnt;
			}
		}
		pos0 = pos;
	}
	if (found >= 0) {
		pos.x -= xx->orig.x;
		pos.y -= xx->orig.y;
		Rotate(&pos, zero, -xx->angle);
		ANGLE_T angle = GetAngleSegs(1, &xx->segs[found], &pos, &segInx, NULL, NULL,
		                             NULL,
		                             NULL);
		return NormalizeAngle(angle + xx->angle);
	} else { return 0.0; }
}


static BOOL_T SplitTurnoutCheckPath(
        wIndex_t segInxEnd,
        PATHPTR_T pp1,
        int dir1,
        PATHPTR_T pp2,
        int dir2,
        trkSeg_p segs,
        coOrd epPos)
{
	wIndex_t segInx1, segInx2;
	EPINX_T segEP;
	coOrd pos;
	DIST_T dist;

	GetSegInxEP(pp2[0], &segInx2, &segEP);
	if (dir2 < 0) { segEP = 1 - segEP; }
	pos = GetSegEndPt(&segs[segInx2], segEP, FALSE, NULL);
	dist = FindDistance(pos, epPos);
	if (dist > connectDistance) {
		return TRUE;
	}
	while (pp2[0]) {
		GetSegInxEP(pp1[0], &segInx1, &segEP);
		GetSegInxEP(pp2[0], &segInx2, &segEP);
		if (segInx1 != segInx2) {
			break;
		}
		if (segInxEnd == segInx2) {
			return TRUE;
		}
		pp1 += dir1;
		pp2 += dir2;
	}
	return FALSE;
}


static BOOL_T SplitTurnoutCheckEP(
        wIndex_t segInx0,
        coOrd epPos,
        PATHPTR_T pp1,
        int dir1,
        PATHPTR_T pp,
        trkSeg_p segs)
{
	while (pp[0]) {
		pp += strlen((char*)pp) + 1;
		while (pp[0]) {
			if (!SplitTurnoutCheckPath(segInx0, pp1, dir1, pp, 1, segs, epPos)) {
				return FALSE;
			}
			while (pp[0]) {
				pp++;
			}
			if (!SplitTurnoutCheckPath(segInx0, pp1, dir1, pp - 1, -1, segs, epPos)) {
				return FALSE;
			}
			pp++;
		}
		pp++;
	}
	return TRUE;
}


EXPORT EPINX_T TurnoutPickEndPt(
        coOrd epPos,
        track_p trk)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	wIndex_t segInx, segInx0;
	EPINX_T segEP;
	PATHPTR_T cp, cq, pps[2];
	coOrd pos;
	DIST_T dist, dists[2];
	int dir;
	EPINX_T ep, epCnt, eps[2];
	BOOL_T unique_eps[2];

	DistanceSegs(xx->orig, xx->angle, xx->segCnt, xx->segs, &epPos, &segInx0);
	Rotate(&epPos, xx->orig, xx->angle);
	epPos.x -= xx->orig.x;
	epPos.y -= xx->orig.y;
	epCnt = GetTrkEndPtCnt(trk);
	cp = GetPaths(trk);
	eps[0] = eps[1] = -1;
	unique_eps[0] = unique_eps[1] = TRUE;
	while (cp[0]) {
		cp += strlen((char*)cp) + 1;
		while (cp[0]) {
			while (cp[0]) {
				GetSegInxEP(cp[0], &segInx, &segEP);
				if (segInx == segInx0) {
					for (dir = 0; dir < 2; dir++) {
						for (cq = cp; cq[dir ? -1 : 1]; cq += (dir ? -1 : 1));
						GetSegInxEP(cq[0], &segInx, &segEP);
						if (dir == 0) { segEP = 1 - segEP; }
						pos = GetSegEndPt(&xx->segs[segInx], segEP, FALSE, NULL);
						dist = FindDistance(pos, epPos);
						if (eps[dir] < 0 || dist < dists[dir]) {
							dists[dir] = dist;
							pos.x += xx->orig.x;
							pos.y += xx->orig.y;
							Rotate(&pos, xx->orig, xx->angle);
							for (ep = 0; ep < epCnt; ep++) {
								if (FindDistance(pos, GetTrkEndPos(trk, ep)) < connectDistance) {
									break;
								}
							}
							if (ep < epCnt) {
								if (eps[dir] >= 0 && eps[dir] != ep) {
									unique_eps[dir] = FALSE;
								}
								eps[dir] = ep;
								dists[dir] = dist;
								pps[dir] = cq;
							}
						}
					}
				}
				cp++;
			}
			cp++;
		}
		cp++;
	}

	for (dir = 0; dir < 2; dir++) {
		if (unique_eps[dir] && eps[dir] >= 0) {
			GetSegInxEP(pps[dir][0], &segInx, &segEP);
			if (dir == 0) { segEP = 1 - segEP; }
			epPos = GetSegEndPt(&xx->segs[segInx], segEP, FALSE, NULL);
			if (!SplitTurnoutCheckEP(segInx0, epPos, pps[dir], dir ? 1 : -1, GetPaths(trk),
			                         xx->segs)) {
				unique_eps[dir] = FALSE;
			}
		}
	}

	if (unique_eps[0] == unique_eps[1]) {
		if (eps[0] >= 0 && eps[1] >= 0) {
			return (dists[0] < dists[1]) ? eps[0] : eps[1];
		}
	}
	if (unique_eps[0] && eps[0] >= 0) {
		return eps[0];
	}
	if (unique_eps[1] && eps[1] >= 0) {
		return eps[1];
	}
	if (eps[0] >= 0 && eps[1] >= 0) {
		return (dists[0] < dists[1]) ? eps[0] : eps[1];
	}
	return eps[0] >= 0 ? eps[0] : eps[1];
}


static PATHPTR_T splitTurnoutPath;
static PATHPTR_T splitTurnoutRoot;
static int splitTurnoutDir;

static void SplitTurnoutCheckEndPt(
        PATHPTR_T path,
        int dir,
        trkSeg_p segs,
        coOrd epPos,
        coOrd splitPos)
{
	PATHPTR_T path0;
	wIndex_t segInx;
	EPINX_T segEP;
	coOrd pos;
	DIST_T dist, minDist;

	path0 = path;
	GetSegInxEP(path[0], &segInx, &segEP);
	if (dir < 0) { segEP = 1 - segEP; }
	pos = GetSegEndPt(&segs[segInx], segEP, FALSE, NULL);
	dist = FindDistance(pos, epPos);
	LOG(log_splitturnout, 1,
	    ("  SPTChkEp P%d DIR:%d SegInx:%d SegEP:%d POS[%0.3f %0.3f] DIST:%0.3f\n",
	     *path, dir, segInx, segEP, pos.x, pos.y, dist));
	if (dist > connectDistance) {
		return;
	}
	minDist = trackGauge;
	while (path[0]) {
		GetSegInxEP(path[0], &segInx, &segEP);
		if (dir < 0) { segEP = 1 - segEP; }
		pos = splitPos;
		dist = DistanceSegs(zero, 0.0, 1, &segs[segInx], &pos, NULL);
		LOG(log_splitturnout, 1, ("  - P:%d SegInx:%d SegEP:%d DIST:%0.3f\n", path[0],
		                          segInx, segEP, dist));
		if (dist < minDist) {
			minDist = dist;
			splitTurnoutPath = path;
			splitTurnoutDir = -dir;
			splitTurnoutRoot = path0;
		}
		path += dir;
	}
}

/*
 * SEGPROC_SPLIT builds the arcs of a Bezier half in its own bezSegs; only a
 * Bezier has them (a straight or curve half leaves bezSegs unset).
 */
static void FreeSplitArcs(trkSeg_p seg)
{
	if (seg->type == SEG_BEZTRK || seg->type == SEG_BEZLIN) {
		DYNARR_FREE(trkSeg_t, seg->bezSegs);
	}
}

EXPORT BOOL_T SplitTurnoutCheck(
        track_p trk,
        coOrd pos,
        EPINX_T ep,
        track_p* leftover,
        EPINX_T* ep0,
        EPINX_T* ep1,
        BOOL_T check,
        coOrd* outPos,
        ANGLE_T* outAngle)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	wIndex_t segInx0, segInx, segCnt;
	EPINX_T segEP, ep2 = 0, epN;
//	EPINX_T epCnt;
	PATHPTR_T pp, pp1, pp2;
	unsigned char c;
	char* cp;
	int posCnt, dir;
//	int pathCnt;
	segProcData_t segProcDataSplit;
	segProcData_t segProcDataNewTrack;
	track_p trk2 = NULL;
	static dynArr_t segIndexMap_da;
#define segIndexMap(N) DYNARR_N( int, segIndexMap_da, N )
	static dynArr_t newPath_da;
#define newPath(N) DYNARR_N( char, newPath_da, N )
	coOrd orig, size, epPos;
	ANGLE_T epAngle;
	PATHPTR_T path;
	int s0, s1;
	trkSeg_t newSeg;

	if ((MyGetKeyState() & WKEY_SHIFT) == 0) {
		if (!check) {
			ErrorMessage(MSG_CANT_SPLIT_TRK, _("Turnout"));
		}
		return FALSE;
	}

	/*
	 * 1. Find segment on path that ends at 'ep'
	 */
//	epCnt = GetTrkEndPtCnt(trk);
	epPos = GetTrkEndPos(trk, ep);
	for (segCnt = 0; segCnt < xx->segCnt
	     && IsSegTrack(&xx->segs[segCnt]); segCnt++);
	Rotate(&pos, xx->orig, -xx->angle);
	pos.x -= xx->orig.x;
	pos.y -= xx->orig.y;
	Rotate(&epPos, xx->orig, -xx->angle);
	epPos.x -= xx->orig.x;
	epPos.y -= xx->orig.y;
	splitTurnoutPath = NULL;
	pp = GetPaths(trk);
	LOG(log_splitturnout, 1,
	    ("SplitTurnoutCheck T%d POS[%0.3f %0.3f] EP:%d CHK:%d EPPOS[%0.3f %0.3f]\n",
	     trk ? GetTrkIndex( trk ): 0, pos.x, pos.y, ep, check, epPos.x, epPos.y));
	while (pp[0]) {
		pp += strlen((char*)pp) + 1;
		while (pp[0]) {
			SplitTurnoutCheckEndPt(pp, 1, xx->segs, epPos, pos);
			if (splitTurnoutPath != NULL) {
				goto foundSeg;
			}
			while (pp[0]) {
				pp++;
			}
			SplitTurnoutCheckEndPt(pp - 1, -1, xx->segs, epPos, pos);
			if (splitTurnoutPath != NULL) {
				goto foundSeg;
			}
			pp++;
		}
		pp++;
	}
	if (!check) {
		ErrorMessage(_("splitTurnout: can't find segment"));
	}
	return FALSE;
foundSeg:

	/*
	 * 2a. Check that all other paths thru found segment are the same
	 */
	GetSegInxEP(splitTurnoutPath[0], &segInx0, &segEP);
	LOG(log_splitturnout, 1, (" Found Seg: %d SEG:%d EP:%d\n", *splitTurnoutPath,
	                          segInx0, segEP));
	pp = GetPaths(trk);
//	pathCnt = 0;
	while (pp[0]) {
		pp += strlen((char*)pp) + 1;
		while (pp[0]) {
			while (pp[0]) {
				GetSegInxEP(pp[0], &segInx, &segEP);
				if (segInx == segInx0) {
					pp1 = splitTurnoutPath;
					pp2 = pp;
					dir = (pp2[0] > 0 ? 1 : -1) * splitTurnoutDir;
					while (pp1[0] && pp2[0]) {
						if (splitTurnoutDir * pp1[0] != dir * pp2[0]) {
							break;
						}
						pp1 += splitTurnoutDir;
						pp2 += dir;
					}
					if (pp1[0] != '\0' || pp2[0] != '\0') {
						if (!check) {
							ErrorMessage(MSG_SPLIT_POS_BTW_MERGEPTS);
						}
						return FALSE;
					}
				}
				pp++;
			}
			pp++;
		}
		pp++;
	}

	/*
	 * 2b. Check that all paths from ep pass thru segInx0
	 */
	if (!SplitTurnoutCheckEP(segInx0, epPos, splitTurnoutRoot, -splitTurnoutDir,
	                         GetPaths(trk), xx->segs)) {
		if (!check) {
			ErrorMessage(MSG_SPLIT_PATH_NOT_UNIQUE);
		}
		return FALSE;
	}

	if (check) {
		segProcDataSplit.getAngle.pos = pos;
		SegProc(SEGPROC_GETANGLE, xx->segs + segInx0, &segProcDataSplit);
		*outAngle = NormalizeAngle(segProcDataSplit.getAngle.angle + xx->angle);
		*outPos = segProcDataSplit.getAngle.pos;
		(*outPos).x += xx->orig.x;
		(*outPos).y += xx->orig.y;
		Rotate(outPos, xx->orig, xx->angle);
		return TRUE;
	}

	/*
	 * 3. Split the found segment.
	 */
	segProcDataSplit.split.pos = pos;
	s0 = (splitTurnoutPath[0] > 0) != (splitTurnoutDir > 0);
	s1 = 1 - s0;
	SegProc(SEGPROC_SPLIT, xx->segs + segInx0, &segProcDataSplit);
	// Both halves own the arcs SEGPROC_SPLIT built, unless one is too short:
	// then the long one is the compound's own segment, whose arcs the
	// compound frees, and both halves are dropped (Development Issues #114)
	BOOL_T splitOwnsArcs = segProcDataSplit.split.length[s0] > minLength &&
	                       segProcDataSplit.split.length[s1] > minLength;
	if (!splitOwnsArcs) {
		FreeSplitArcs(&segProcDataSplit.split.newSeg[0]);
		FreeSplitArcs(&segProcDataSplit.split.newSeg[1]);
	}
	if (segProcDataSplit.split.length[s1] <= minLength) {
		if (splitTurnoutPath[splitTurnoutDir] == '\0') {
			return FALSE;
		}
		segProcDataSplit.split.length[s0] += segProcDataSplit.split.length[s1];
		segProcDataSplit.split.length[s1] = 0;
		segProcDataSplit.split.newSeg[s0] = xx->segs[segInx0];
		epPos = GetSegEndPt(&segProcDataSplit.split.newSeg[s0], s1, FALSE, &epAngle);
	} else if (segProcDataSplit.split.length[s0] <= minLength) {
		segProcDataSplit.split.length[s1] += segProcDataSplit.split.length[s0];
		segProcDataSplit.split.length[s0] = 0;
		segProcDataSplit.split.newSeg[s1] = xx->segs[segInx0];
		epPos = GetSegEndPt(&segProcDataSplit.split.newSeg[s1], s0, FALSE, &epAngle);
		epAngle += 180.0;
	} else {
		epPos = GetSegEndPt(&segProcDataSplit.split.newSeg[s1], s0, FALSE, &epAngle);
		epAngle += 180.0;
	}

	/*
	 * 4. Map the old segments to new
	 */
	DYNARR_SET(int, segIndexMap_da, xx->segCnt);
	for (segInx = 0; segInx < xx->segCnt; segInx++) {
		segIndexMap(segInx) = segInx + 1;
	}
	pp = splitTurnoutPath;
	if (segProcDataSplit.split.length[s0] > minLength) {
		pp += splitTurnoutDir;
	}
	while (*pp) {
		GetSegInxEP(*pp, &segInx, &segEP);
		segIndexMap(segInx) = -segIndexMap(segInx);
		pp += splitTurnoutDir;
	}
	for (segInx = posCnt = 0; segInx < xx->segCnt; segInx++) {
		if (segIndexMap(segInx) > 0) {
			segIndexMap(segInx) = ++posCnt;
		}
	}
	// Borrows the points and text of the old array, but owns its arcs
	dynArr_t splitSegs_da;
#define splitSegs(N) DYNARR_N(trkSeg_t, splitSegs_da, N)
	DYNARR_INIT(trkSeg_t, splitSegs_da);
	DYNARR_SET(trkSeg_t, splitSegs_da, posCnt);
	for (segInx = posCnt = 0; segInx < xx->segCnt; segInx++) {
		if (segIndexMap(segInx) > 0) {
			if (segInx == segInx0) {
				splitSegs(segIndexMap(segInx) - 1) = segProcDataSplit.split.newSeg[s0];
			} else {
				splitSegs(segIndexMap(segInx) - 1) = xx->segs[segInx];
			}
			// The copy gets its own arcs: MoveSegs() below rebuilds them and
			// must not write into the old array's, which is freed in step 8
			DYNARR_INIT(trkSeg_t, splitSegs(segIndexMap(segInx) - 1).bezSegs);
			posCnt++;
		}
	}
	if (splitOwnsArcs) {
		// Its copy in splitSegs_da was detached above: nothing else uses them
		FreeSplitArcs(&segProcDataSplit.split.newSeg[s0]);
	}

	/*
	 * 5. Remap paths by removing trailing segments
	 */
	pp = GetPaths(trk);
	DYNARR_SET(char, newPath_da, GetPathsLength(pp));
	pp1 = (PATHPTR_T)&newPath(0);
	while (*pp) {
		strcpy((char*)pp1, (char*)pp);
		pp += strlen((char*)pp) + 1;
		pp1 += strlen((char*)pp1) + 1;
		while (*pp) {
			while (*pp) {
				GetSegInxEP(*pp, &segInx, &segEP);
				if (segIndexMap(segInx) > 0) {
					c = segIndexMap(segInx);
					if (*pp < 0) {
						c = -c;
					}
					*pp1++ = c;
				}
				pp++;
			}
			*pp1++ = '\0';
			pp++;
		}
		*pp1++ = '\0';
		pp++;
	}
	*pp1++ = '\0';

	/*
	 * 6. Reorigin segments
	 */
	GetSegBounds(zero, 0, splitSegs_da.cnt, &splitSegs(0), &orig, &size);
	orig.x = -orig.x;
	orig.y = -orig.y;
	MoveSegs(splitSegs_da.cnt, &splitSegs(0), orig);
	epPos.x += orig.x;
	epPos.y += orig.y;
	cp = strchr(xx->title, '\t');
	if (cp) {
		if (strncmp(cp + 1, "Split ", 6) != 0) {
			memcpy(message, xx->title, cp - xx->title + 1);
			strcpy(message + (cp - xx->title + 1), "Split ");
			strcat(message, cp + 1);
		} else {
			strcpy(message, xx->title);
		}
	} else {
		sprintf(message, "Split %s", xx->title);
	}

	/*
	 * 7. Convert trailing segments to new tracks
	 */
	path = splitTurnoutPath;
	if (segProcDataSplit.split.length[s1] < minLength) {
		path += splitTurnoutDir;
	}
	while (path[0]) {
		GetSegInxEP(path[0], &segInx, &segEP);
		s0 = (path[0] > 0) != (splitTurnoutDir > 0);
		if (segInx0 != segInx) {
			newSeg = xx->segs[segInx];
		} else {
			newSeg = segProcDataSplit.split.newSeg[s1];
		}
		MoveSegs(1, &newSeg, xx->orig);
		RotateSegs(1, &newSeg, xx->orig, xx->angle);
		SegProc(SEGPROC_NEWTRACK, &newSeg, &segProcDataNewTrack);
		if (segInx0 == segInx && splitOwnsArcs) {
			// The new track built its own arcs. Free this copy's, not those
			// of newSeg[s1]: MoveSegs() and RotateSegs() rebuilt them here,
			// and could have moved them
			FreeSplitArcs(&newSeg);
		}
		if (*leftover == NULL) {
			*ep0 = segProcDataNewTrack.newTrack.ep[s0];
			*leftover = trk2 = segProcDataNewTrack.newTrack.trk;
			ep2 = 1 - *ep0;
		} else {
			epN = segProcDataNewTrack.newTrack.ep[s0];
			ConnectTracks(trk2, ep2, segProcDataNewTrack.newTrack.trk, epN);
			trk2 = segProcDataNewTrack.newTrack.trk;
			ep2 = 1 - epN;
		}
		path += splitTurnoutDir;
	}

	/*
	 * 8. Replace segments, paths, and endPt in original turnout
	 */
	xx->split = TRUE;
	Rotate(&orig, zero, xx->angle);
	xx->orig.x -= orig.x;
	xx->orig.y -= orig.y;
	// The new array gets its own points and text (CloneFilledDraw()), and an
	// Undo snapshot has its own copy of the old one (StoreCompound()), so
	// the old one can go (Development Issues #110)
	wIndex_t oldSegCnt = xx->segCnt;
	trkSeg_p oldSegs = xx->segs;
	xx->segCnt = splitSegs_da.cnt;
	xx->segs = (trkSeg_p)memdup(&splitSegs(0),
	                            splitSegs_da.cnt * sizeof splitSegs(0));
	CloneFilledDraw(xx->segCnt, xx->segs, TRUE);
	FreeFilledDraw(oldSegCnt, oldSegs);
	MyFree(oldSegs);
	// The copies in splitSegs_da built their own arcs (MoveSegs() above)
	for (int i = 0; i < splitSegs_da.cnt; i++) {
		if (splitSegs(i).type == SEG_BEZTRK || splitSegs(i).type == SEG_BEZLIN) {
			DYNARR_FREE(trkSeg_t, splitSegs(i).bezSegs);
		}
	}
	DYNARR_FREE(trkSeg_t, splitSegs_da);
#undef splitSegs
	SetPaths(trk, (PATHPTR_T)&newPath(0));
	epAngle = NormalizeAngle(xx->angle + epAngle);
	epPos.x += xx->orig.x;
	epPos.y += xx->orig.y;
	Rotate(&epPos, xx->orig, xx->angle);
	SetTrkEndPoint(trk, ep, epPos, epAngle);
	ComputeCompoundBoundingBox(trk);

	return TRUE;
}

static BOOL_T SplitTurnout(
        track_p trk,
        coOrd pos,
        EPINX_T ep,
        track_p* leftover,
        EPINX_T* ep0,
        EPINX_T* ep1)
{
	return SplitTurnoutCheck(trk, pos, ep, leftover, ep0, ep1, FALSE, NULL, NULL);
}

static BOOL_T CheckTraverseTurnout(
        track_p trk,
        coOrd pos)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	coOrd pos1;
	DIST_T d;
	PATHPTR_T pathCurr;
	int segInx;
	EPINX_T segEP;

	LOG(log_traverseTurnout, 1, ("CheckTraverseTurnout( T%d, [%0.3f %0.3f])\n",
	                             GetTrkIndex(trk), pos.x, pos.y))
	Rotate(&pos, xx->orig, -xx->angle);
	pos.x -= xx->orig.x;
	pos.y -= xx->orig.y;
	LOG(log_traverseTurnout, 1, ("After rotation = [%0.3f %0.3f])\n", pos.x, pos.y))

	PATHPTR_T pathName = GetCurrPath(trk);
	for (pathCurr = pathName + strlen((char*)pathName) + 1;
	     pathCurr[0] || pathCurr[1]; pathCurr++) {
		LOG(log_traverseTurnout, 1, ("P[%d] = %d ", pathCurr - GetPaths(trk),
		                             pathCurr[0]))
		if (pathCurr[-1] == 0) {
			GetSegInxEP(pathCurr[0], &segInx, &segEP);
			pos1 = GetSegEndPt(&xx->segs[segInx], segEP, FALSE, NULL);
			d = FindDistance(pos, pos1);
			LOG(log_traverseTurnout, 1, ("d=%0.3f\n", d))
			if (d < connectDistance) {
				return TRUE;
			}
		}
		if (pathCurr[1] == 0) {
			GetSegInxEP(pathCurr[0], &segInx, &segEP);
			pos1 = GetSegEndPt(&xx->segs[segInx], 1 - segEP, FALSE, NULL);
			d = FindDistance(pos, pos1);
			LOG(log_traverseTurnout, 1, ("d=%0.3f\n", d))
			if (d < connectDistance) {
				return TRUE;
			}
		}
	}
	LOG(log_traverseTurnout, 1, (" not found\n"))
	return FALSE;
}


static BOOL_T TraverseTurnout(
        traverseTrack_p trvTrk,
        DIST_T* distR)
{
	track_p trk = trvTrk->trk;
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	coOrd pos0, pos1, pos2;
	DIST_T d, dist;
	PATHPTR_T path, pathCurr;
	trkSeg_p segPtr;
	EPINX_T ep, epCnt, ep2;
	int segInx;
	EPINX_T segEP;
	segProcData_t segProcData;

	d = DIST_INF;
	pos0 = trvTrk->pos;
	Rotate(&pos0, xx->orig, -xx->angle);
	pos0.x -= xx->orig.x;
	pos0.y -= xx->orig.y;
	dist = *distR;
	LOG(log_traverseTurnout, 1,
	    ("TraverseTurnout( T%d, [%0.3f %0.3f] [%0.3f %0.3f], A%0.3f, D%0.3f\n",
	     GetTrkIndex(trk), trvTrk->pos.x, trvTrk->pos.y, pos0.x, pos0.y, trvTrk->angle,
	     *distR))
	pathCurr = 0;
	path = GetCurrPath(trk);
	for (path += strlen((char*)path) + 1; path[0] || path[1]; path++) {
		if (path[0] == 0) {
			continue;
		}
		GetSegInxEP(path[0], &segInx, &segEP);
		segPtr = xx->segs + segInx;
		segProcData.distance.pos1 = pos0;
		SegProc(SEGPROC_DISTANCE, segPtr, &segProcData);
		if (segProcData.distance.dd < d) {
			d = segProcData.distance.dd;
			pos2 = segProcData.distance.pos1;
			pathCurr = path;
		}
	}
	if (d > 10 || pathCurr == 0) {
		ErrorMessage("traverseTurnout: Not near: %0.3f", d);
		return FALSE;
	}
	LOG(log_traverseTurnout, 1, ("  PC=%d ", pathCurr[0]))
	GetSegInxEP(pathCurr[0], &segInx, &segEP);
	segPtr = xx->segs + segInx;
	segProcData.traverse1.pos = pos2;
	segProcData.traverse1.angle = -xx->angle + trvTrk->angle;
	SegProc(SEGPROC_TRAVERSE1, segPtr, &segProcData);
	dist += segProcData.traverse1.dist;
	//Get ready for Traverse2 - copy all Traverse1 first
	BOOL_T backwards = segProcData.traverse1.backwards;
	BOOL_T segs_backwards = segProcData.traverse1.segs_backwards;
	BOOL_T neg = segProcData.traverse1.negative;
	int BezSegInx = segProcData.traverse1.BezSegInx;

	// Backwards means universally we going towards EP=0 on this segment.
	// But the overall direction we are going can have two types of reversal,
	// a curve that is flipped is negative (the end points are reversed) which Traverse1 handles,
	// and a path can also be reversed (negative path number) and will have segEP = 1
	BOOL_T turnout_backwards = backwards;
	if (segEP) { turnout_backwards = !turnout_backwards; } //direction modified if path reversed

	LOG(log_traverseTurnout, 2, (" SI%d TB%d SP%d B%d SB%d N%d BSI%d D%0.3f\n",
	                             segInx, turnout_backwards, segEP, backwards, segs_backwards, neg, BezSegInx,
	                             dist))
	while (*pathCurr) {
		//Set up Traverse2
		GetSegInxEP(pathCurr[0], &segInx, &segEP);
		segPtr = xx->segs + segInx;
		segProcData.traverse2.segDir = backwards;
		segProcData.traverse2.dist = dist;
		segProcData.traverse2.BezSegInx = BezSegInx;
		segProcData.traverse2.segs_backwards = segs_backwards;
		SegProc(SEGPROC_TRAVERSE2, segPtr, &segProcData);
		if (segProcData.traverse2.dist <= 0) {
			*distR = 0;
			REORIGIN(trvTrk->pos, segProcData.traverse2.pos, xx->angle, xx->orig);
			trvTrk->angle = NormalizeAngle(xx->angle + segProcData.traverse2.angle);
			LOG(log_traverseTurnout, 2, ("  -> [%0.3f %0.3f] A%0.3f D%0.3f\n",
			                             trvTrk->pos.x, trvTrk->pos.y, trvTrk->angle, *distR))
			return TRUE;
		}
		dist = segProcData.traverse2.dist;			//Remainder after segment
		pathCurr += (turnout_backwards ? -1 : 1);		//Use master direction for turnout
		//Redrive Traverse 1 for each segment for Bezier - to pick up backwards elements
		if (pathCurr[0] == '\0') { continue; }          //
		//Set up Traverse1 - copy all of Traverse2 values first
		GetSegInxEP(pathCurr[0], &segInx, &segEP);
		segPtr = xx->segs + segInx;
		ANGLE_T angle = segProcData.traverse2.angle;
		coOrd pos = segProcData.traverse2.pos;
		LOG(log_traverseTurnout, 1, (" Loop2-1 SI%d SP%d [%0.3f %0.3f] A%0.3f D%0.3f\n",
		                             segInx, segEP, pos.x, pos.y, angle, dist))
		segProcData.traverse1.pos = pos;
		segProcData.traverse1.angle = angle;
		SegProc(SEGPROC_TRAVERSE1, segPtr, &segProcData);
		// dist += segProcData.traverse1.dist;	               //Add distance from end to pos (could be zero or whole length if backwards)
		backwards = segProcData.traverse1.backwards;
		segs_backwards = segProcData.traverse1.segs_backwards;
		neg = segProcData.traverse1.negative;
		BezSegInx = segProcData.traverse1.BezSegInx;
		LOG(log_traverseTurnout, 1, (" Loop1-2 B%d SB%d N%d BSI%d D%0.3f\n", backwards,
		                             segs_backwards, neg, BezSegInx, dist))
	}

	pathCurr += (turnout_backwards ? 1 : -1);
	pos1 = MapPathPos(xx, pathCurr[0], (turnout_backwards ? 0 : 1));
	*distR = dist;
	epCnt = GetTrkEndPtCnt(trk);
	ep = 0;
	dist = FindDistance(pos1, GetTrkEndPos(trk, 0));
	for (ep2 = 1; ep2 < epCnt; ep2++) {
		d = FindDistance(pos1, GetTrkEndPos(trk, ep2));
		if (d < dist) {
			dist = d;
			ep = ep2;
		}
	}
	if (dist > connectDistance) {
		trk = NULL;
		trvTrk->pos = pos1;
	} else {
		trvTrk->pos = GetTrkEndPos(trk, ep);
		trvTrk->angle = GetTrkEndAngle(trk, ep);
		trk = GetTrkEndTrk(trk, ep);
	}
	dist = FindDistance(trvTrk->pos, pos1);
	LOG(log_traverseTurnout, 1, ("  -> [%0.3f %0.3f] A%0.3f D%0.3f\n",
	                             trvTrk->pos.x, trvTrk->pos.y, trvTrk->angle, *distR))
	trvTrk->trk = trk;
	return TRUE;
}


static STATUS_T ModifyTurnout(track_p trk, wAction_t action, coOrd pos)
{
	struct extraDataCompound_t* xx;
	// cppcheck-suppress variableScope -- static cross-call state: this modal drag/rotate command
	// handler is invoked repeatedly (C_DOWN/C_MOVE/C_UP/etc) with different wAction_t values over
	// time, and ep set on one call must survive to be read on a later call; cppcheck's single-pass
	// analysis can't see that cross-call read-after-write dependency, so it wrongly suggests
	// narrowing into a single call's branch (confirmed via SF #752/#759 investigation)
	static EPINX_T ep;
//	static wBool_t curved;

	xx = GET_EXTRA_DATA(trk, T_TURNOUT, extraDataCompound_t);
	if (xx->special == TOadjustable) {
		switch (action) {
		case C_START:
			ep = -1;
//			curved = FALSE;
			return C_CONTINUE;
		case C_DOWN:
			ep = PickUnconnectedEndPoint(pos, trk);
			if (ep == -1) {
				return C_ERROR;
			}
			UndrawNewTrack(trk);
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			tempSegs(0).type = SEG_STRTRK;
			tempSegs(0).lineWidth = 0;
			tempSegs(0).u.l.pos[0] = GetTrkEndPos(trk, 1 - ep);
			InfoMessage(_("Drag to change track length"));
			return C_CONTINUE;
		case C_MOVE: {
			DIST_T d = FindDistance(tempSegs(0).u.l.pos[0], pos);
			if (d < xx->u.adjustable.minD) {
				d = xx->u.adjustable.minD;
			} else if (d > xx->u.adjustable.maxD) {
				d = xx->u.adjustable.maxD;
			}
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			Translate(&tempSegs(0).u.l.pos[1], tempSegs(0).u.l.pos[0], GetTrkEndAngle(trk,
			                ep), d);
			if (action == C_MOVE) {
				InfoMessage(_("Length=%s"), FormatDistance(d));
			}
			return C_CONTINUE;
		}
		case C_UP: {
			DIST_T d = FindDistance(tempSegs(0).u.l.pos[0], tempSegs(0).u.l.pos[1]);
			ChangeAdjustableEndPt(trk, ep, d);
			return C_TERMINATE;
		}
		default:
			return C_CONTINUE;
		}
	}

	return ExtendTrackFromOrig(trk, action, pos);
}


/**
 * turnout/compound-specific implementation of GetTrackParams() -- see
 * that function's own doc comment (track.c) for the general contract.
 * The `PARAMS_TURNOUT` branch (used by GetTrkLength()) walks the
 * turnout's current path (GetCurrPath()) to find the nearest track
 * segment to `pos` and sum the path's track length from there.
 *
 * That walk only trusts segments where IsSegTrack() is true (trkseg.h)
 * -- a turnout/compound part's PATH data can reference a non-track
 * segment (e.g. a decorative SEG_POLY outline, on a malformed custom
 * part that's really a signal or other prop reusing the turnout/
 * compound mechanism, not a genuine switch). SegProc()'s dispatch
 * (trkseg.c) has no case for anything but the four track segment types
 * and aborts the whole program on anything else -- confirmed via a
 * real crash report, SF #778 (root-caused via a full coredump
 * backtrace: a redraw needing this turnout's length hit exactly this
 * path). A turnout whose current path has no track segments at all
 * legitimately gets a zero `params->len`, not a crash.
 *
 * \param[in] inx which GetTrackParams() query mode (PARAMS_TURNOUT
 *     handled here; others fall through to the generic end-point/curve
 *     handling below)
 * \param[in] trk the turnout/compound track
 * \param[in] pos position used to pick the nearest path/segment
 * \param[out] params filled in; params->len is 0.0 if the current path
 *     has no real track segments
 */
static BOOL_T GetParamsTurnout(int inx, track_p trk, coOrd pos,
                               trackParams_t* params)
{
	params->type = curveTypeStraight;
	if (inx == PARAMS_TURNOUT) {
		struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
		                                 extraDataCompound_t);
		params->len = 0.0;
		int epCnt = GetTrkEndPtCnt(trk);
		if (epCnt < 3) {
			double d = DIST_INF;
			BOOL_T foundTrackSeg = FALSE;
			params->centroid = zero;
			//calculate path length from endPt (either to end or to other end)
			segProcData_t segProcData;
			int segInx;
			int segEP;
			trkSeg_p segPtr;
			PATHPTR_T path, pathCurr;
			//Find starting seg on path (nearest to end Pt)
			path = GetCurrPath(trk);
			pathCurr = path;
			for (path += strlen((char*)path) + 1; path[0] || path[1]; path++) {
				if (path[0] == 0) {
					continue;
				}
				GetSegInxEP(path[0], &segInx, &segEP);
				/* A turnout/compound part's own PATH can reference a segment
				 * that isn't actually track (e.g. a decorative SEG_POLY
				 * outline on a malformed custom part that's really a signal
				 * or other prop, not a real switch) -- confirmed via a real
				 * crash report (SF #778): SegProc()'s dispatch has no case
				 * for anything but the four track segment types and
				 * CHECKMSG(FALSE, ...)-aborts the whole program on
				 * anything else. Bounds-check segInx too, same defensive
				 * reasoning -- a malformed part's path could just as easily
				 * reference an out-of-range index. Skip both cases (as if
				 * this path entry contributed nothing) rather than trusting
				 * every path-referenced segment is walkable. */
				if (segInx < 0 || segInx >= xx->segCnt) {
					continue;
				}
				segPtr = xx->segs + segInx;
				if (!IsSegTrack(segPtr)) {
					continue;
				}
				segProcData.distance.pos1 = pos;
				SegProc(SEGPROC_DISTANCE, segPtr, &segProcData);
				if (segProcData.distance.dd < d) {
					d = segProcData.distance.dd;
					pathCurr = path;
					foundTrackSeg = TRUE;
				}
			}
			d = 0.0;
			/* Only walk the length-summing loop below if a real track
			 * segment was actually found above -- otherwise pathCurr is
			 * still its initial value (the start of the path-name area,
			 * never advanced into real segment-index bytes) and walking it
			 * would read garbage, same crash risk as above by a different
			 * route. A turnout whose current path has no track segments
			 * at all (e.g. the malformed-part case SF #778 was filed
			 * against) legitimately has zero path length. */
			if (foundTrackSeg) {
				GetSegInxEP(pathCurr[0], &segInx, &segEP);
				//Loop through segs on path from endPt adding
				while (pathCurr[0]) {
					GetSegInxEP(pathCurr[0], &segInx, &segEP);
					if (segInx >= 0 && segInx < xx->segCnt) {
						trkSeg_p seg = xx->segs + segInx;
						if (IsSegTrack(seg)) {
							SegProc(SEGPROC_LENGTH, seg, &segProcData);
							d += segProcData.length.length;
						}
					}
					pathCurr += segEP ? 1 : -1;
				}
			}
			params->len = d;
		} else {
			// Centroid is middle of bounding box
			coOrd lo, hi;
			GetBoundingBox( trk, &hi, &lo );
			params->centroid.x = (lo.x + hi.x) / 2.0;
			params->centroid.y = (lo.y + hi.y) / 2.0;
			params->len = FindDistance(params->centroid,
			                           pos) * 2;  //Times two because it will be halved by track.c
		}
		return TRUE;
	}
	if ((inx == PARAMS_CORNU) || (inx == PARAMS_EXTEND)) {
		params->type = curveTypeStraight;
		params->arcR = 0.0;
		params->arcP = zero;
		params->ep = PickEndPoint(pos, trk);
		params->circleOrHelix = FALSE;
		if (params->ep >= 0) {
			params->angle = GetTrkEndAngle(trk, params->ep);
			params->track_angle = params->angle + (params->ep ? 0 : 180);
		} else {
			params->angle = params->track_angle = 0;
			return FALSE;
		}
		/* Find the path we are closest to */
//		PATHPTR_T pathCurr = 0;
		int segInx, subSegInx;
		trkSeg_p segPtr;
		DIST_T d = DIST_INF;
		struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
		                                 extraDataCompound_t);
		/* Get parms from that seg */
		wBool_t back, negative;
		coOrd segPos = pos;
		Rotate(&segPos, xx->orig, -xx->angle);
		segPos.x -= xx->orig.x;
		segPos.y -= xx->orig.y;

		params->track_angle = GetAngleSegs(		  		//Find correct subSegment
		                              xx->segCnt, xx->segs,
		                              &segPos, &segInx, &d, &back, &subSegInx, &negative);
		if (segInx == -1) { return FALSE; }
		segPtr = xx->segs + segInx;
		switch (segPtr->type) {
		case SEG_BEZTRK:
			if (negative != back) { params->track_angle = NormalizeAngle(params->track_angle + 180); }  //Bezier is in reverse
			segPtr = xx->segs + segInx;
			trkSeg_p subSegPtr = &DYNARR_N(trkSeg_t,segPtr->bezSegs,subSegInx);
			if (subSegPtr->type == SEG_CRVTRK) {
				params->type = curveTypeCurve;
				params->arcR = fabs(subSegPtr->u.c.radius);
				params->arcP = subSegPtr->u.c.center;
				params->arcP.x += xx->orig.x;
				params->arcP.y += xx->orig.y;
				Rotate(&params->arcP, xx->orig, xx->angle);
				params->arcA0 = subSegPtr->u.c.a0;
				params->arcA1 = subSegPtr->u.c.a1;
			}
			return TRUE;
			break;
		case SEG_CRVTRK:
			params->type = curveTypeCurve;
			params->arcR = fabs(segPtr->u.c.radius);
			params->arcP = segPtr->u.c.center;
			params->arcP.x += xx->orig.x;
			params->arcP.y += xx->orig.y;
			Rotate(&params->arcP, xx->orig, xx->angle);
			params->arcA0 = segPtr->u.c.a0;
			params->arcA1 = segPtr->u.c.a1;
			return TRUE;
			break;
		default:
			LOG( log_turnout, 1, ( "unexpected segPtr->type %d in GetParamsTurnout\n",
			                       segPtr->type ) )
			break;
		}
		params->arcR = 0.0;
		params->arcP = zero;
		params->ep = PickEndPoint(pos, trk);   //Nearest
		if (params->ep >= 0) {
			params->angle = GetTrkEndAngle(trk, params->ep);
			params->track_angle = params->angle + (params->ep ? 0 : 180);
		} else {
			params->angle = params->track_angle = 0;
			return FALSE;
		}
		return TRUE;
	}
	if ((inx == PARAMS_1ST_JOIN) || (inx == PARAMS_2ND_JOIN)) {
		params->ep = PickEndPoint(pos, trk);
	} else {
		params->ep = PickUnconnectedEndPointSilent(pos, trk);
	}
	if (params->ep == -1) {
		return FALSE;
	}
	params->lineOrig = GetTrkEndPos(trk, params->ep);
	params->lineEnd = params->lineOrig;
	params->len = 0.0;
	params->angle = GetTrkEndAngle(trk, params->ep);
	params->arcR = 0.0;
	return TRUE;
}


static BOOL_T MoveEndPtTurnout(track_p* trk, EPINX_T* ep, coOrd pos, DIST_T d0)
{
	ANGLE_T angle0;
	DIST_T d;
	track_p trk1;

	angle0 = GetTrkEndAngle(*trk, *ep);
	d = FindDistance(GetTrkEndPos(*trk, *ep), pos);
	if (d0 > 0.0) {
		d -= d0;
		if (d < 0.0) {
			ErrorMessage(MSG_MOVED_BEFORE_END_TURNOUT);
			return FALSE;
		}
		Translate(&pos, pos, angle0 + 180, d0);
	}
	if (d > minLength) {
		trk1 = NewStraightTrack(GetTrkEndPos(*trk, *ep), pos);
		CopyAttributes(*trk, trk1);
		ConnectTracks(*trk, *ep, trk1, 0);
		*trk = trk1;
		*ep = 1;
		DrawNewTrack(*trk);
	}
	return TRUE;
}


static BOOL_T QueryTurnout(track_p trk, int query)
{
	switch (query) {
	case Q_IGNORE_EASEMENT_ON_EXTEND:
	case Q_DRAWENDPTV_1:
	case Q_CAN_GROUP:
	case Q_ISTRACK:
	case Q_NOT_PLACE_FROGPOINTS:
	case Q_HAS_DESC:
	case Q_MODIFY_REDRAW_DONT_UNDRAW_TRACK:
	case Q_MODIFY_CAN_SPLIT:
	case Q_IS_TURNOUT:
		return TRUE;
	case Q_CAN_PARALLEL:
		if (GetTrkEndPtCnt(trk) == 2
		    && fabs(GetTrkEndAngle(trk, 0) - GetTrkEndAngle(trk, 1)) == 180.0) {
			return TRUE;
		} else {
			return FALSE;
		}
	case Q_CAN_NEXT_POSITION: {
		PATHPTR_T path = GetPaths( trk ); // QueryTurnout
		for ( path += strlen((char*)path) + 1; path[0] || path[1]; path++ );
		return ( path[2] != 0 );
	}
	case Q_CORNU_CAN_MODIFY:
	default:
		return FALSE;
	}
}


static wIndex_t drawTurnoutPositionWidth = 3;
static void DrawTurnoutPositionIndicator(
        track_p trk,
        wDrawColor color)
{
	struct extraDataCompound_t* xx = GET_EXTRA_DATA(trk, T_TURNOUT,
	                                 extraDataCompound_t);
	PATHPTR_T path, path1;
	coOrd pos0 = zero, pos1;
	trkSeg_p seg;
	BOOL_T multiPart = FALSE;

	// Only 1 path?  Don't draw
	if ( ! QueryTurnout( trk, Q_CAN_NEXT_POSITION ) ) {
		return;
	}

	path = GetCurrPath(trk);

	//Is this a multi-part path?
	path1 = path;
	for (path1 += strlen((char*)path1) + 1; path1[0]; path1++);
	if (path1[1] != 0) { multiPart = TRUE; }


	for (path += strlen((char*)path); path[0] || path[1]; path++) {

		if (path[0] == 0) {
			pos0 = MapPathPos(xx, path[1], 0);
			if ((tempD.scale <= 10) || !multiPart) {
				seg = MapPathSeg(xx, path[1]);
				DrawSegsO(&tempD, trk, xx->orig, xx->angle, seg, 1, GetTrkGauge(trk), color,
				          DTS_CENTERONLY);
			}
		} else if (path[1] == 0) {
			pos1 = MapPathPos(xx, path[0], 1);
			if ((tempD.scale > 10) && multiPart) {
				DrawLine(&tempD, pos0, pos1, drawTurnoutPositionWidth, color);
			} else {
				seg = MapPathSeg(xx, path[0]);
				DrawSegsO(&tempD, trk, xx->orig, xx->angle, seg, 1, GetTrkGauge(trk), color,
				          DTS_CENTERONLY);
			}
		} else if ((tempD.scale <= 10) || !multiPart) {
			seg = MapPathSeg(xx, path[0]);
			DrawSegsO(&tempD, trk, xx->orig, xx->angle, seg, 1, GetTrkGauge(trk), color,
			          DTS_CENTERONLY);
		}
	}
}


EXPORT void AdvanceTurnoutPositionIndicator(
        track_p trk,
        coOrd pos,
        coOrd* posR,
        ANGLE_T* angleR)
{
	traverseTrack_t trvtrk;
	DIST_T dist;

	CHECK( GetTrkType(trk) == T_TURNOUT );

	SetCurrPathIndex(trk, GetCurrPathIndex(trk) + 1);
	InfoMessage(_("Turnout %d Path: %s"), GetTrkIndex(trk), GetCurrPath(trk));
	if (angleR == NULL || posR == NULL) {
		return;
	}
	trvtrk.trk = trk;
	trvtrk.length = 0;
	trvtrk.dist = 0;
	trvtrk.pos = *posR;
	trvtrk.angle = *angleR;
	dist = 0;
	if (!TraverseTurnout(&trvtrk, &dist)) {
		return;
	}
	if (NormalizeAngle(trvtrk.angle - *angleR + 90.0) > 180) {
		trvtrk.angle = NormalizeAngle(trvtrk.angle + 180.0);
	}
	*posR = trvtrk.pos;
	*angleR = trvtrk.angle;
}

/**
 * Create a parallel track for a turnout.
 *
 *
 * \param trk IN existing track
 * \param pos IN ??
 * \param sep IN distance between existing and new track
 * \param factor IN scale factor
 * \param newTrk OUT new track piece
 * \param p0R OUT starting point of new piece
 * \param p1R OUT ending point of new piece
 * \param track IN whether new piece is a track
 * \return    always TRUE
 */

static BOOL_T MakeParallelTurnout(
        track_p trk,
        coOrd pos,
        DIST_T sep,
        DIST_T factor,
        track_p* newTrk,
        coOrd* p0R,
        coOrd* p1R,
        BOOL_T track)
{
	ANGLE_T angle = GetTrkEndAngle(trk, 1);
	struct extraDataCompound_t* yy;
	coOrd* endPts;
	int i;
	int option;
	DIST_T d;

	if (NormalizeAngle(FindAngle(GetTrkEndPos(trk, 0), pos) - GetTrkEndAngle(trk,
	                   1)) < 180.0) {
		angle += 90;
	} else {
		angle -= 90;
	}

	/*
	 * get all endpoints of current piece and translate them for the new piece
	 */
	endPts = MyMalloc(GetTrkEndPtCnt(trk) * sizeof(coOrd));
	for (i = 0; i < GetTrkEndPtCnt(trk); i++) {
		Translate(&(endPts[i]), GetTrkEndPos(trk, i), angle, sep);
	}

	/*
	 * get information about the current piece and copy data
	 */

	if (newTrk) {
		if (track) {
			TempEndPtsSet(2);
			SetEndPt( TempEndPt(0), endPts[0], GetTrkEndAngle(trk,0));
			SetEndPt( TempEndPt(1), endPts[1], GetTrkEndAngle(trk,1));

			yy = GET_EXTRA_DATA(trk, T_TURNOUT, extraDataCompound_t);


			PATHPTR_T paths = GetPaths(trk); // MakeParallelTurnout
			*newTrk = NewCompound(T_TURNOUT, 0,
			                      GetEndPtPos(TempEndPt(0)), GetEndPtAngle(TempEndPt(0)) + 90.0,
			                      yy->title, 2, TempEndPt(0), paths,
			                      yy->segCnt, yy->segs);
			struct extraDataCompound_t* xx = GET_EXTRA_DATA(*newTrk, T_TURNOUT,
			                                 extraDataCompound_t);
			xx->customInfo = yy->customInfo;

			/*	if (connection((int)curTurnoutEp).trk) {
				CopyAttributes( connection((int)curTurnoutEp).trk, newTrk );
				SetTrkScale( newTrk, curScaleInx );
			} */
			xx->special = yy->special;
			xx->pathOverRide = yy->pathOverRide;
			xx->pathNoCombine = yy->pathNoCombine;

			xx->u = yy->u;
			if ( xx->special == TOpier ) {
				// The parallel copy owns its name
				xx->u.pier.name = MyStrdup( yy->u.pier.name );
			}

			SetDescriptionOrig(*newTrk);
			xx->descriptionOff = zero;
			xx->descriptionSize = zero;

			SetTrkElev(*newTrk, GetTrkElevMode(trk), GetTrkElev(trk));
			GetTrkEndElev(trk, 0, &option, &d);
			SetTrkEndElev(*newTrk, 0, option, d, NULL);
			GetTrkEndElev(trk, 1, &option, &d);
			SetTrkEndElev(*newTrk, 1, option, d, NULL);
		} else {
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			tempSegs(0).color = wDrawColorBlack;
			tempSegs(0).lineWidth = 0;
			tempSegs(0).type = SEG_STRLIN;
			tempSegs(0).u.l.pos[0] = endPts[0];
			tempSegs(0).u.l.pos[1] = endPts[1];
			*newTrk = MakeDrawFromSeg(zero, 0.0, &tempSegs(0));
		}
	} else {
		/* draw some temporary track while command is in process */
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).color = wDrawColorBlack;
		tempSegs(0).lineWidth = 0;
		tempSegs(0).type = track ? SEG_STRTRK : SEG_STRLIN;
		tempSegs(0).u.l.pos[0] = endPts[0];
		tempSegs(0).u.l.pos[1] = endPts[1];
	}

	if (p0R) { *p0R = endPts[0]; }
	if (p1R) { *p1R = endPts[1]; }

	MyFree(endPts);
	return TRUE;
}

static wBool_t CompareTurnout(track_cp trk1, track_cp trk2)
{
	struct extraDataCompound_t* xx1 = GET_EXTRA_DATA(trk1, T_TURNOUT,
	                                  extraDataCompound_t);
	const struct extraDataCompound_t* xx2 = GET_EXTRA_DATA(trk2, T_TURNOUT,
	                                        extraDataCompound_t);
	char* cp = message + strlen(message);
	REGRESS_CHECK_POS("Orig", xx1, xx2, orig)
	REGRESS_CHECK_ANGLE("Angle", xx1, xx2, angle)
	REGRESS_CHECK_INT("Handlaid", xx1, xx2, handlaid)
	REGRESS_CHECK_INT("Flipped", xx1, xx2, flipped)
	REGRESS_CHECK_INT("Ungrouped", xx1, xx2, ungrouped)
	REGRESS_CHECK_INT("Split", xx1, xx2, split)
	REGRESS_CHECK_STR("Title", xx1, xx2, title)
	/* desc orig is not stable
	REGRESS_CHECK_POS( "DescOrig", xx1, xx2, descriptionOrig ) */
	REGRESS_CHECK_POS("DescOff", xx1, xx2, descriptionOff)
	REGRESS_CHECK_POS("DescSize", xx1, xx2, descriptionSize)
	return CompareSegs(xx1->segs, xx1->segCnt, xx2->segs, xx2->segCnt);
}

static trackCmd_t turnoutCmds = {
	"TURNOUT ",
	DrawTurnout,
	DistanceCompound,
	DescribeCompound,
	DeleteCompound,
	WriteCompound,
	ReadTurnout,
	MoveCompound,
	RotateCompound,
	RescaleCompound,
	NULL,
	GetAngleTurnout,
	SplitTurnout,
	TraverseTurnout,
	EnumerateCompound,
	NULL, /*redraw*/
	NULL, /*trim*/
	NULL, /*merge*/
	ModifyTurnout,
	NULL, /* getLength */
	GetParamsTurnout,
	MoveEndPtTurnout,
	QueryTurnout,
	UngroupCompound,
	FlipCompound,
	DrawTurnoutPositionIndicator,
	AdvanceTurnoutPositionIndicator,
	CheckTraverseTurnout,
	MakeParallelTurnout,
	NULL,
	NULL,
	ReplayCompound,
	StoreCompound,
	NULL,
	CompareTurnout,
	ReleaseCompound,
	KeepCompound
};


#ifdef TURNOUTCMD
/*****************************************
 *
 *   Turnout Dialog
 *
 */

static coOrd maxTurnoutDim;

static void AddTurnout(void);


static wControl_p turnoutW;


static void RescaleTurnout(void)
{
	DIST_T xscale, yscale;
	wWinPix_t ww, hh;
	DIST_T w, h;
	if ( curTurnout == NULL ) {
		return;
	}
	wDrawGetSize(turnoutD.d, &ww, &hh);
	w = ww / turnoutD.dpi;
	h = hh / turnoutD.dpi;
	xscale = (curTurnout->size.x + trackGauge*2) / w;
	yscale = (curTurnout->size.y + trackGauge*2) / h;
	turnoutD.scale = max(xscale, yscale);
	if (turnoutD.scale == 0.0) {
		turnoutD.scale = 1.0;
	}
	turnoutD.size.x = w * turnoutD.scale;
	turnoutD.size.y = h * turnoutD.scale;
	return;
}


static void TurnoutChangeList(long changes)
{
	static const char* lastScaleName = NULL;
	if (turnoutW == NULL) {
		return;
	}
	wListSetIndex(turnoutListL, 0);
	if ((!wWinIsVisible(turnoutW)) ||
	    (((changes & CHANGE_SCALE) == 0 || lastScaleName == curScaleName) &&
	     (changes & CHANGE_PARAMS) == 0)) {
		return;
	}
	lastScaleName = curScaleName;
	//curTurnout = NULL;
	curTurnoutEp = 0;
	wControlShow((wControl_p)turnoutListL, FALSE);
	wListClear(turnoutListL);
	maxTurnoutDim.x = maxTurnoutDim.y = 0.0;
	if (turnoutInfo_da.cnt <= 0) {
		return;
	}
	curTurnout = TurnoutAdd(LABEL_TABBED | LABEL_MANUF | LABEL_PARTNO | LABEL_DESCR,
	                        GetLayoutCurScale(), turnoutListL, &maxTurnoutDim, -1);
	wListSetIndex(turnoutListL, turnoutInx);
	wControlShow((wControl_p)turnoutListL, TRUE);
	if (curTurnout == NULL) {
		wDrawClear(turnoutD.d);
		return;
	}
	turnoutD.orig.x = -trackGauge;
	turnoutD.orig.y = -trackGauge;
	maxTurnoutDim.x += 2 * trackGauge;
	maxTurnoutDim.y += 2 * trackGauge;
	/*RescaleTurnout();*/
	RedrawTurnout( turnoutD.d, NULL, 0, 0 );
	return;
}

/**
 * Update the Add Fixed-Track list after a change of scale or parameter
 * files (TurnoutChangeList()). Selecting a list entry from code, and
 * clearing the list, which makes GTK select the next row, call
 * TurnoutDlgUpdate() as a click would: listFromCode keeps it from placing
 * the floating part or putting another part in its place.
 *
 * \param changes IN what changed, CHANGE_*
 */
static void TurnoutChange(long changes)
{
	listFromCode = TRUE;
	TurnoutChangeList(changes);
	listFromCode = FALSE;
}

static void RedrawTurnout( wControl_p d, void * context, wWinPix_t x,
                           wWinPix_t y )
{
	RescaleTurnout();
	LOG(log_turnout, 2, ("SelTurnout(%s)\n",
	                     (curTurnout ? curTurnout->title : "<NULL>")))

	wDrawClear(turnoutD.d);
	if (curTurnout == NULL) {
		return;
	}
	turnoutD.orig.x = curTurnout->orig.x - trackGauge;
	turnoutD.orig.y = (curTurnout->size.y + curTurnout->orig.y) - turnoutD.size.y +
	                  trackGauge;
	DrawSegs(&turnoutD, zero, 0.0, curTurnout->segs, curTurnout->segCnt,
	         trackGauge, wDrawColorBlack);
	curTurnoutEp = 0;
	HilightEndPt();
}


static void TurnoutOk(void const * arg)
{
	AddTurnout();
	Reset();
}


static wBool_t TurnoutDlgUpdate(
        paramGroup_cp pg,
        int inx,
        void* valueP)
{
	turnoutInfo_t* to;
	if (inx != I_LIST) { return(FALSE); }
	to = (turnoutInfo_t*)wListGetItemContext(pg->paramPtr[inx].control,
	        (wIndex_t) * (long*)valueP);
	// A part picked in the list places the floating one first and takes its
	// place. A selection made while TurnoutChange() rebuilds the list does
	// neither: TurnoutChange() keeps the current part where it can.
	if (!listFromCode) {
		AddTurnout();
		curTurnout = to;
	}
	RedrawTurnout( turnoutD.d, NULL, 0, 0 );

	return(FALSE);
}


static wIndex_t TOpickEndPoint(
        coOrd p,
        turnoutInfo_t* to)
{
	wIndex_t inx, i;
	DIST_T d;

	d = FindDistance(p, GetEndPtPos(to->endPt));

	inx = 0;
	for (i = 1; i < to->endCnt; i++) {
		coOrd posI = GetEndPtPos(EndPtIndex(to->endPt, i));
		DIST_T dd = FindDistance(p, posI);
		if (dd < d) {
			d = dd;
			inx = i;
		}
	}
	return inx;
}


static void HilightEndPt(void)
{
	coOrd p, s;
	trkEndPt_p epp = EndPtIndex( curTurnout->endPt, (EPINX_T)curTurnoutEp );
	p.x = GetEndPtPos(epp).x - trackGauge;
	p.y = GetEndPtPos(epp).y - trackGauge;
	s.x = s.y = trackGauge * 2.0 /*+ turnoutD.minSize*/;
	DrawHilight(&turnoutD, p, s, FALSE);
}


static void SelTurnoutEndPt(
        wIndex_t action,
        coOrd pos)
{
	if (action != C_DOWN) { return; }
	if ( curTurnout == NULL ) { return; }

	curTurnoutEp = TOpickEndPoint(pos, curTurnout);
	HilightEndPt();
	LOG(log_turnout, 3, (" selected (action=%d) %ld\n", action, curTurnoutEp))
}
#endif

/****************************************
 *
 * GRAPHICS COMMANDS
 *
 */

/*
 * STATE INFO
 */
static struct {
	int state;
	coOrd pos;
	coOrd place;
	track_p trk;
	ANGLE_T angle;
	coOrd rot0, rot1;
} Dto;

static dynArr_t vector_da;
#define vector(N) DYNARR_N( vector_t, vector_da, N )

typedef struct {
	DIST_T off;
	ANGLE_T angle;
	EPINX_T ep;
	track_p trk;
} vector_t;

/*
 * PlaceTurnoutTrial
 *
 * OUT Track 	- the Track that the Turnout is closest to
 * IN/OUT Pos	- Position of the Turnout end
 * OUT Angle1   - The angle on the Track at the position
 * OUT Angle2   - The angle of the Turnout (can be reversed from Angle 2 if the point is to the left)
 * OUT Count	- The number of connections
 * OUT Max		- The maximum distance between the ends and the connection points
 * OUT Vector   - An array of end points positions and offsets
 */
static void PlaceTurnoutTrial(
        track_p* trkR,
        coOrd* posR,
        ANGLE_T* angle1R,
        ANGLE_T* angle2R,
        int* connCntR,
        DIST_T* maxDR,
        vector_t* v)
{
	coOrd pos = *posR;
	EPINX_T ep0, ep1;
	track_p trk, trk1;
	coOrd epPos, conPos;
	int connCnt = 0;
	DIST_T maxD = 0;
	coOrd testP = pos;

	if (*trkR && (GetTrkDistance(*trkR,
	                             &testP) < trackGauge)) {   //Have Track, stick with it unless outside bounds
		trk = *trkR;
		pos = testP;
	} else { *trkR = trk = OnTrack(&pos, FALSE, TRUE); }
	if ((trk) != NULL &&
	    !QueryTrack(trk, Q_CANNOT_PLACE_TURNOUT) &&
	    (ep0 = PickEndPoint(pos, trk)) >= 0 &&
	    !(GetTrkType(trk) == T_TURNOUT &&
	      (trk1 = GetTrkEndTrk(trk, ep0)) &&
	      GetTrkType(trk1) == T_TURNOUT) &&
	    !GetLayerFrozen(GetTrkLayer(trk)) &&
	    !GetLayerModule(GetTrkLayer(trk))) {
		ANGLE_T angle;
		epPos = GetTrkEndPos(trk, ep0);
		DIST_T d = FindDistance(pos, epPos);
		if (d <= minLength) {
			pos = epPos;
		}
		if (GetTrkType(trk) == T_TURNOUT) {				//Only on the end
			ep0 = ep1 = PickEndPoint(pos, trk);
			angle = GetTrkEndAngle(trk, ep0);
		} else {
			angle = GetAngleAtPoint(trk, pos, &ep0, &ep1);
			if (ep0 == 1) { angle = NormalizeAngle(angle + 180); }      //Reverse if curve backwards
		}
		angle = NormalizeAngle(angle + 180.0);
		if (NormalizeAngle(FindAngle(pos, *posR) - angle) < 180.0 && ep0 != ep1) {
			angle = NormalizeAngle(angle + 180);
		}
		*angle2R = angle;
		trkEndPt_p epp = EndPtIndex( curTurnout->endPt, (EPINX_T)curTurnoutEp );
		epPos = GetEndPtPos(epp);
		*angle1R = angle = NormalizeAngle(angle - GetEndPtAngle(epp) );
		Rotate(&epPos, zero, angle);
		pos.x -= epPos.x;
		pos.y -= epPos.y;
		*posR = pos;			//The place the Turnout end sits
		LOG(log_turnout, 3, ("placeTurnout T%d (%0.3f %0.3f) A%0.3f\n",
		                     GetTrkIndex(trk), pos.x, pos.y, angle))
		/*InfoMessage( "Turnout(%d): Angle=%0.3f", GetTrkIndex(trk), angle );*/
//			track_p ctrk = NULL;
//		int ccnt = 0;
//		DIST_T clarge = DIST_INF;
		for (int i = 0; i < curTurnout->endCnt; i++) {
			coOrd posI = GetEndPtPos(EndPtIndex(curTurnout->endPt,(EPINX_T)i));
			epPos = AddCoOrd(pos, posI, angle);
			ANGLE_T epAngle = NormalizeAngle(GetEndPtAngle(EndPtIndex(curTurnout->endPt,
			                                 (EPINX_T)i)) + angle);
			conPos = epPos;
			trk = OnTrack(&conPos, FALSE, TRUE);
			if (trk != NULL &&
			    !GetLayerFrozen(GetTrkLayer(trk)) &&
			    !GetLayerModule(GetTrkLayer(trk))) {
				ANGLE_T aa;
				v->off = FindDistance(epPos, conPos);
				v->angle = FindAngle(epPos, conPos);
				if (GetTrkType(trk) == T_TURNOUT) {
					ep0 = ep1 = PickEndPoint(conPos, trk);
					aa = GetTrkEndAngle(trk, ep0);
				} else {
					aa = GetAngleAtPoint(trk, conPos, &ep0, &ep1);
					if (ep0) {				//Backwards - so reverse
						aa = NormalizeAngle(aa + 180);
					}
				}
				v->ep = i;
				aa = fabs(DifferenceBetweenAngles(aa, epAngle));
				if (QueryTrack(trk, Q_IS_CORNU)) {			//Make sure only two conns to each Cornu
					int k = 0;
					v->trk = trk;
					for (int j = 0; j < i; j++) {
						if (vector(j).trk == trk) { k++; }
					}
					if (k < 2) {						//Already two conns to this track
						connCnt++;
						if (v->off > maxD) {
							maxD = v->off;
						}
						v++;

					}
				} else if ((IsClose(v->off) && (aa < connectAngle || aa>180 - connectAngle) &&
				            !(GetTrkType(trk) == T_TURNOUT &&
				              (trk1 = GetTrkEndTrk(trk, ep0)) &&
				              GetTrkType(trk1) == T_TURNOUT))) {
					if (v->off > maxD) {
						maxD = v->off;
					}
					connCnt++;
					v++;
				}
			}
		}
	} else {
		trk = NULL;
		*trkR = NULL;
	}
	*connCntR = connCnt;
	*maxDR = maxD;
}


static void PlaceTurnout(
        coOrd pos, track_p trk)
{
	coOrd p, pos1, pos2;
	track_p trk1, trk2;
	ANGLE_T a, a1, a2;
	int connCnt1, connCnt2;
	DIST_T maxD1, maxD2;
	vector_t* V, * maxV;



	pos1 = Dto.place = Dto.pos = pos;
	LOG(log_turnout, 1, ("Place Turnout @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
	if (curTurnoutEp >= (long)curTurnout->endCnt) {
		curTurnoutEp = 0;
	}
	DYNARR_SET(vector_t, vector_da, curTurnout->endCnt);
	if (trk) { trk1 = trk; }
	else { trk1 = NULL; }
	PlaceTurnoutTrial(&trk1, &pos1, &a1, &a2, &connCnt1, &maxD1, &vector(0));
	if (connCnt1 > 0) {
		Dto.pos = pos1;		//First track pos
		LOG(log_turnout, 1, (" trial 1 @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
		Dto.trk = trk1;		//Track
		Dto.angle = a1;		//Angle of track to put down
		if (((MyGetKeyState() & WKEY_SHIFT) == 0) && (connCnt1 > 1)
		    && (maxD1 >= 0.001)) {  //Adjust if not Shift
			maxV = &vector(0);
			for (int i = 1; i < connCnt1; i++) {		//Ignore first point
				V = &vector(i);
				if (V->off > maxV->off) {
					maxV = V;
				}
			}
			ANGLE_T a3 = NormalizeAngle(Dto.angle + GetEndPtAngle(EndPtIndex(
			                                    curTurnout->endPt,
			                                    maxV->ep)));
			a = NormalizeAngle(a2 - a3);
			DIST_T sina = sin(D2R(a));
			if (fabs(sina) > 0.01) {
				DIST_T d = maxV->off / sina;
				if (NormalizeAngle(maxV->angle - a3) > 180) {
					d = -d;
				}
				Translate(&pos2, pos, a2, d);
				trk2 = trk1;
				PlaceTurnoutTrial(&trk2, &pos2, &a2, &a, &connCnt2, &maxD2, &vector(0));
				if (connCnt2 >= connCnt1 && maxD2 < maxD1) {
					Dto.pos = pos2;
					LOG(log_turnout, 1, (" trial 2 @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
					Dto.trk = trk2;
					Dto.angle = a2;
					maxD1 = maxD2;
					connCnt1 = connCnt2;
				}
			}
		}
	}
	if (connCnt1 > 0) {
		FormatCompoundTitle(listLabels, curTurnout->title);
		InfoMessage(_("%d connections, max distance %0.3f (%s)"),
		            connCnt1, PutDim(maxD1), message);
	} else {
		Dto.trk = NULL;
		FormatCompoundTitle(listLabels, curTurnout->title);
		InfoMessage(_("0 connections (%s)"), message);
		p = GetEndPtPos(EndPtIndex(curTurnout->endPt,(EPINX_T)curTurnoutEp));
		Rotate(&p, zero, Dto.angle);
		Dto.pos.x = pos.x - p.x;
		Dto.pos.y = pos.y - p.y;
		LOG(log_turnout, 1, (" final @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
	}
}

static void AddTurnout(void)
{
	track_p newTrk;
	track_p trk, trk1;
	struct extraDataCompound_t* xx;
	coOrd epPos;
	EPINX_T ep0, ep1, epx, epy;
	wIndex_t i;
	typedef struct {
		track_p trk;
		EPINX_T ep;
	} junk_t;
	static dynArr_t connection_da;
	static dynArr_t leftover_da;
#define connection(N) DYNARR_N( junk_t, connection_da, N )
#define leftover(N) DYNARR_N( junk_t, leftover_da, N )
	BOOL_T visible;
	BOOL_T no_ties;
	BOOL_T noConnections;
	coOrd p0, p1;

	if (Dto.state == 0) {
		return;
	}

	CHECK( curTurnout->segCnt >= 1 );
	CHECK(	curTurnout->endCnt >= 1 );

	UndoStart(_("Place New Turnout"), "addTurnout");

	TempEndPtsSet( curTurnout->endCnt);
	DYNARR_SET(junk_t, connection_da, curTurnout->endCnt);
	DYNARR_SET(junk_t, leftover_da, curTurnout->endCnt);

	for (i = 0; i < curTurnout->endCnt; i++) {
		coOrd posI;
		trkEndPt_p epp = EndPtIndex( curTurnout->endPt, i);
		posI = GetEndPtPos( epp );
		SetEndPt( TempEndPt(i), AddCoOrd(Dto.pos, posI, Dto.angle),
		          NormalizeAngle(GetEndPtAngle(epp) + Dto.angle) );
	}

	AuditTracks("addTurnout begin");

	for (i = 0; i < curTurnout->endCnt; i++) {
		AuditTracks("addTurnout [%d]", i);
		connection(i).trk = leftover(i).trk = NULL;
		connection(i).ep = -1;
		leftover(i).ep = -1;
		/* connect each endPt ... */
		epPos = GetEndPtPos( TempEndPt(i) );
		trk = OnTrack(&epPos, FALSE, TRUE);
		if (trk != NULL
		    &&    //Adjust epPos onto existing track
		    (!GetLayerFrozen(GetTrkLayer(trk))) &&
		    (!GetLayerModule(GetTrkLayer(trk))) &&
		    (!QueryTrack(trk, Q_CANNOT_PLACE_TURNOUT))) {
			DIST_T d;
			ANGLE_T a, aa;
			LOG(log_turnout, 1, ("ep[%d] on T%d @(%0.3f %0.3f)\n",
			                     i, GetTrkIndex(trk), epPos.x, epPos.y))
			DIST_T dd = DIST_INF;
			int nearest = -1;
			for (int j = 0; j < curTurnout->endCnt; j++) {
				DIST_T dd1 = FindDistance( epPos, GetEndPtPos(TempEndPt(j)));
				if (dd > dd1) {
					dd = dd1;
					nearest = j;
				}
			}
			if (nearest != i) { continue; }    //Not this one
			d = FindDistance(GetEndPtPos(TempEndPt(i)), epPos);
			if (GetTrkType(trk) == T_TURNOUT) {
				ep0 = ep1 = PickEndPoint(epPos, trk);
				a = GetTrkEndAngle(trk, ep0);
			} else {
				a = GetAngleAtPoint(trk, epPos, &ep0, &ep1);
			}
			aa = fabs(DifferenceBetweenAngles(a, GetEndPtAngle(TempEndPt(i))));
			if ((QueryTrack(trk, Q_IS_CORNU) && (d < trackGauge * 2)) ||
			    ((IsClose(d) && (((ep0 != ep1) && (aa <= connectAngle))
			                     || ((aa <= connectAngle) || (aa > 180 - connectAngle))) &&
			      !(GetTrkType(trk) == T_TURNOUT &&
			        (trk1 = GetTrkEndTrk(trk, ep0)) &&
			        GetTrkType(trk1) == T_TURNOUT)))) {
				/* ... if they are close enough to a track and line up */
				if (aa < 90) {
					epx = ep1;
					epy = ep0;
				} else {
					epx = ep0;
					epy = ep1;
				}
				LOG(log_turnout, 1, ("   Attach! epx=%d\n", epx))
				if ((epx != epy) &&
				    ((d = FindDistance(GetTrkEndPos(trk, epy), epPos)) < minLength) &&
				    ((trk1 = GetTrkEndTrk(trk, epy)) != NULL)) {
					epx = GetEndPtConnectedToMe(trk1, trk);
					trk = trk1;
				}
				/* split the track at the intersection point */
				AuditTracks("addTurnout [%d] before splitTrack", i);
				if (SplitTrack(trk, epPos, epx, &leftover(i).trk, TRUE)) {
					AuditTracks("addTurnout [%d], after splitTrack", i);
					/* remember so we can fix up connection later */
					connection(i).trk = trk;
					connection(i).ep = epx;
					if (leftover(i).trk != NULL) {
						leftover(i).ep = 1 - epx;
						/* did we already split this track? */
						for (wIndex_t j = 0; j < i; j++) {
							if (connection(i).trk == leftover(j).trk) {
								/* yes.  Remove the latest leftover piece */
								LOG(log_turnout, 1, ("   deleting leftover T%d\n",
								                     GetTrkIndex(leftover(i).trk)))
								AuditTracks("addTurnout [%d] before delete", i);
								UndrawNewTrack(leftover(i).trk);
								DeleteTrack(leftover(i).trk, FALSE);
								AuditTracks("addTurnout [%d] before delete", i);
								leftover(i).trk = NULL;
								leftover(i).ep = -1;
								leftover(j).trk = NULL; //Forget this leftover
								leftover(j).ep = -1;
								break;
							}
						}
					}
				}
			}
		}
	}

	AuditTracks("addTurnout after loop");

	/*
	 * copy data */

	newTrk = NewCompound(T_TURNOUT, 0, Dto.pos, Dto.angle, curTurnout->title,
	                     TempEndPtsCount(), TempEndPt(0), GetParamPaths(curTurnout), curTurnout->segCnt,
	                     curTurnout->segs);
	xx = GET_EXTRA_DATA(newTrk, T_TURNOUT, extraDataCompound_t);
	xx->customInfo = curTurnout->customInfo;
	if (connection((int)curTurnoutEp).trk) {
		CopyAttributes(connection((int)curTurnoutEp).trk, newTrk);
		SetTrkScale(newTrk, GetLayoutCurScale());
	}
	xx->special = curTurnout->special;
	xx->u = curTurnout->u;
	xx->pathOverRide = curTurnout->pathOverRide;
	xx->pathNoCombine = curTurnout->pathNoCombine;

	/* Make the connections */

	visible = FALSE;
	no_ties = FALSE;
	noConnections = TRUE;
	AuditTracks("addTurnout T%d before connection", GetTrkIndex(newTrk));
	for (i = 0; i < curTurnout->endCnt; i++) {
		if (connection(i).trk != NULL) {
			if (GetTrkEndTrk(connection(i).trk, connection(i).ep)) { continue; }
			p0 = GetTrkEndPos(newTrk, i);
			p1 = GetTrkEndPos(connection(i).trk, connection(i).ep);
			ANGLE_T a0 = GetTrkEndAngle(newTrk, i);
			ANGLE_T a1 = GetTrkEndAngle(connection(i).trk, connection(i).ep);
			ANGLE_T a = fabs(DifferenceBetweenAngles(a0 + 180, a1));
			DIST_T d = FindDistance(p0, p1);
			if (QueryTrack(connection(i).trk, Q_IS_CORNU)) {
				ANGLE_T cornuA = DifferenceBetweenAngles(FindAngle(p0, p1), a0);
				if (IsClose(d) || fabs(cornuA) <= 90.0) {
					trk1 = connection(i).trk;
					ep0 = connection(i).ep;
					if (GetTrkEndTrk(trk1, ep0)) { continue; }
					DrawEndPt(&mainD, trk1, ep0, wDrawColorWhite);
					trackParams_t params;
					GetTrackParams(PARAMS_EXTEND, newTrk, GetTrkEndPos(newTrk, i), &params);
					SetCornuEndPt(trk1, ep0, GetTrkEndPos(newTrk, i), params.arcP,
					              NormalizeAngle(params.angle + 180.0), params.arcR);
					ConnectTracks(newTrk, i, trk1, ep0);
					DrawEndPt(&mainD, trk1, ep0, wDrawColorBlack);
				}
			} else if (d < connectDistance && (a <= connectAngle)) {
				noConnections = FALSE;
				trk1 = connection(i).trk;
				ep0 = connection(i).ep;
				DrawEndPt(&mainD, trk1, ep0, wDrawColorWhite);
				ConnectTracks(newTrk, i, trk1, ep0);
				visible |= GetTrkVisible(trk1);
				no_ties |= GetTrkNoTies(trk1);
				DrawEndPt(&mainD, trk1, ep0, wDrawColorBlack);
			}
		}
	}
	if (noConnections) {
		visible = TRUE;
	}
	SetTrkVisible(newTrk, visible);
	SetTrkNoTies(newTrk, no_ties);
	SetTrkBridge(newTrk, FALSE);
	SetTrkRoadbed(newTrk, FALSE);

	AuditTracks("addTurnout T%d before dealing with leftovers",
	            GetTrkIndex(newTrk));
	/* deal with the leftovers */
	for (i = 0; i < curTurnout->endCnt; i++) {
		trk = leftover(i).trk;
		if (trk != NULL) {
			CHECK( !IsTrackDeleted(trk) );
			/* move endPt beyond the turnout */
			/* it it is short then delete it */
			coOrd off;
			DIST_T maxX;
			track_p lt = leftover(i).trk;
			if (QueryTrack(lt, Q_IS_CORNU)) {
				UndrawNewTrack(lt);
				DeleteTrack(lt, TRUE);
				leftover(i).trk = NULL;
				continue;
			}
			EPINX_T ep, le = leftover(i).ep, nearest_ep = -1;
			coOrd pos, nearest_pos = zero;
			ANGLE_T nearest_angle = 0.0;
			DIST_T nearest_radius = 0.0;
			coOrd nearest_center = zero;
			trackParams_t params;
			maxX = 0.0;
			DIST_T dd = DIST_INF;
			ANGLE_T a = NormalizeAngle(GetTrkEndAngle(lt, le) + 180.0);
			for (ep = 0; ep < curTurnout->endCnt; ep++) {
				FindPos(&off, NULL, GetTrkEndPos(newTrk, ep), GetTrkEndPos(lt, le), a,
				        DIST_INF);
				pos = GetTrkEndPos(newTrk, ep);
				DIST_T d = GetTrkDistance(lt, &pos);
				if ((d < dd) && (d < trackGauge / 2)) {
					ANGLE_T ltEndA = GetTrkEndAngle(lt, le);
					ANGLE_T a2 = fabs(DifferenceBetweenAngles(GetTrkEndAngle(newTrk, ep),
					                  ltEndA + 180));
					if (GetTrkEndTrk(newTrk, ep) == NULL) { //Not if joined already
						if (a2 < 90 && QueryTrack(lt, Q_IS_CORNU)) { //And Cornu in the right direction
							GetTrackParams(PARAMS_EXTEND, newTrk, GetTrkEndPos(newTrk, ep), &params);
							nearest_pos = GetTrkEndPos(newTrk, ep);
							nearest_angle = NormalizeAngle(params.angle + 180.0);
							nearest_radius = params.arcR;
							nearest_center = params.arcP;
							nearest_ep = ep;
						}
						dd = d;
					}
				}
				if (off.x > maxX) {
					maxX = off.x;
				}
			}
			maxX += trackGauge;
			pos = Dto.pos;
			if (QueryTrack(lt, Q_IS_CORNU)) {
				if (nearest_ep >= 0) {
					SetCornuEndPt(lt, le, nearest_pos, nearest_center, nearest_angle,
					              nearest_radius);
					ConnectTracks(newTrk, nearest_ep, lt, le);
				} else {
					UndrawNewTrack(lt);
					DeleteTrack(lt, TRUE);
					leftover(i).trk = NULL;
				}
			} else {
				/* the trim may delete lt (a new track: freed at once) */
				TRKINX_T ltIndex = GetTrkIndex(lt);
				AuditTracks("addTurnout T%d[%d] before trimming L%d[%d]", GetTrkIndex(newTrk),
				            i, ltIndex, le);
				TrimTrack(lt, le, maxX, nearest_pos, nearest_angle, nearest_radius,
				          nearest_center);
				leftover(i).trk = NULL;
				AuditTracks("addTurnout T%d[%d] after trimming L%d[%d]", GetTrkIndex(newTrk), i,
				            ltIndex, le);

			}
		}
	}

	SetDescriptionOrig(newTrk);
	xx->descriptionOff = zero;
	xx->descriptionSize = zero;

	DrawNewTrack(newTrk);

	AuditTracks("addTurnout T%d returns", GetTrkIndex(newTrk));
	UndoEnd();
	Dto.state = 0;
	Dto.trk = NULL;
	Dto.angle = 0.0;
}


static void TurnoutRotate(void* pangle)
{
	if (Dto.state == 0) {
		return;
	}
	ANGLE_T angle = (ANGLE_T)VP2L(pangle);
	angle /= 1000.0;
	Dto.pos = cmdMenuPos;
	Rotate(&Dto.pos, cmdMenuPos, angle);
	Dto.angle += angle;
	TempRedraw(); // TurnoutRotate
}

static dynArr_t anchors_da;
#define anchors(N) DYNARR_N(trkSeg_t,anchors_da,N)

static void CreateArrowAnchor(coOrd pos, ANGLE_T a, DIST_T len)
{
	DYNARR_APPEND(trkSeg_t, anchors_da, 1);
	int i = anchors_da.cnt - 1;
	anchors(i).type = SEG_STRLIN;
	anchors(i).lineWidth = 0;
	anchors(i).u.l.pos[0] = pos;
	Translate(&anchors(i).u.l.pos[1], pos, NormalizeAngle(a + 135), len);
	anchors(i).color = wDrawColorBlue;
	DYNARR_APPEND(trkSeg_t, anchors_da, 1);
	i = anchors_da.cnt - 1;
	anchors(i).type = SEG_STRLIN;
	anchors(i).lineWidth = 0;
	anchors(i).u.l.pos[0] = pos;
	Translate(&anchors(i).u.l.pos[1], pos, NormalizeAngle(a - 135), len);
	anchors(i).color = wDrawColorBlue;
}

static void CreateRotateAnchor(coOrd pos)
{
	DIST_T d = tempD.scale * 0.15;
	DYNARR_APPEND(trkSeg_t, anchors_da, 1);
	int i = anchors_da.cnt - 1;
	anchors(i).type = SEG_CRVLIN;
	anchors(i).lineWidth = 0.5;
	anchors(i).u.c.center = pos;
	anchors(i).u.c.a0 = 180.0;
	anchors(i).u.c.a1 = 360.0;
	anchors(i).u.c.radius = d * 2;
	anchors(i).color = wDrawColorAqua;
	coOrd head;					//Arrows
	for (int j = 0; j < 3; j++) {
		Translate(&head, pos, j * 120, d * 2);
		CreateArrowAnchor(head, NormalizeAngle((j * 120) + 90), d);
	}
}

static void CreateMoveAnchor(coOrd pos)
{
	DYNARR_SET(trkSeg_t, anchors_da, anchors_da.cnt + 5);
	DrawArrowHeads(&DYNARR_N(trkSeg_t, anchors_da, anchors_da.cnt - 5), pos, 0,
	               TRUE, wDrawColorBlue);
	DYNARR_SET(trkSeg_t, anchors_da, anchors_da.cnt + 5);
	DrawArrowHeads(&DYNARR_N(trkSeg_t, anchors_da, anchors_da.cnt - 5), pos, 90,
	               TRUE, wDrawColorBlue);
}

/**
 * End the running turnout command, as Esc would, if the turnout it is placing
 * comes from a parameter file that is about to be deleted.
 *
 * \param[in] fileIndex parameter file
 */

static void CancelPlacementFromFile(int fileIndex)
{
	wIndex_t cmdInx = GetCurrentCommand();

	if (Dto.state != 0 && curTurnout != NULL &&
	    curTurnout->paramFileIndex == fileIndex &&
	    (cmdInx == turnoutCmdInx || cmdInx == turnoutHotBarCmdInx)) {
		Reset();
		InfoMessage(_("The part being placed is no longer available"));
	}
}

/**
 * End the placement of a turnout that can't be used any more: after a scale
 * change it may not fit the new scale, and Custom Management may have
 * deleted it. Otherwise TurnoutChange() would put the first part of the new
 * list in its place, and that part, or the old one when the dialog is
 * hidden, would float at the old position, ready to be placed. Ends the
 * command, as the unloading of the part's file does
 * (CancelPlacementFromFile()).
 *
 * A change notification of its own, registered before TurnoutChange(), so
 * it sees the part before the list is rebuilt, and also when the part is
 * placed from the hot bar or with the dialog hidden, which TurnoutChange()
 * ignores.
 *
 * \param changes IN what changed, CHANGE_*
 */
static void TurnoutPlacementChange(long changes)
{
	wIndex_t cmdInx = GetCurrentCommand();

	if ((changes & (CHANGE_SCALE | CHANGE_PARAMS)) == 0 ||
	    Dto.state == 0 || curTurnout == NULL ||
	    (cmdInx != turnoutCmdInx && cmdInx != turnoutHotBarCmdInx) ||
	    TurnoutUsable(curTurnout, GetLayoutCurScale())) {
		return;
	}
	Reset();
	if (IsParamValid(curTurnout->paramFileIndex) && curTurnout->segCnt > 0) {
		InfoMessage(_("The part being placed doesn't fit the layout scale"));
	} else {
		InfoMessage(_("The part being placed is no longer available"));
	}
}

/**
 * Process the mouse events for laying track.
 *
 * \param action IN event type
 * \param pos    IN mouse position
 * \return    		next state
 */

EXPORT STATUS_T CmdTurnoutAction(
        wAction_t action,
        coOrd pos)
{
	ANGLE_T angle;
	static BOOL_T validAngle;
	static coOrd origPos;

	switch (action & 0xFF) {

	case C_START:
		Dto.state = 0;
		Dto.trk = NULL;
		Dto.angle = 0.0;
		DYNARR_RESET(trkSeg_t, anchors_da);
		SetAllTrackSelect(FALSE);
		return C_CONTINUE;

	case wActionMove:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (Dto.state && (MyGetKeyState() & WKEY_CTRL)) {
			CreateRotateAnchor(pos);
		} else {
			CreateMoveAnchor(pos);
		}
		return C_CONTINUE;
		break;
	case C_DOWN:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		PlaceTurnout(pos, NULL);
		Dto.state = 1;
		return C_CONTINUE;

	case C_MOVE:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		if (curTurnoutEp >= (long)curTurnout->endCnt) {
			curTurnoutEp = 0;
		}
		Dto.state = 1;
		PlaceTurnout(pos, Dto.trk);
		return C_CONTINUE;

	case C_UP:
		DYNARR_RESET(trkSeg_t, anchors_da);
		InfoMessage(
		        _("Left-Drag to place, Ctrl+Left-Drag or Right-Drag to Rotate, Space or Enter to accept, Esc to Cancel"));
		return C_CONTINUE;

	case C_RDOWN:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		if (Dto.state == 0) {
			Dto.pos = pos;      // If first, use pos, otherwise use current
			LOG(log_turnout, 1, ("RDOWN @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
		}
		Dto.rot0 = Dto.rot1 = pos;
		Dto.state = 2;
		origPos = Dto.pos;
		Rotate(&origPos, Dto.rot0,
		       -(Dto.angle + GetEndPtAngle(EndPtIndex(curTurnout->endPt,
		                                   (EPINX_T)curTurnoutEp))));
		validAngle = FALSE;
		return C_CONTINUE;

	case C_RMOVE:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		Dto.rot1 = pos;
		if (FindDistance(Dto.rot0, Dto.rot1) > 0.1 * mainD.scale) {
			angle = FindAngle(Dto.rot0, Dto.rot1);
			if (!validAngle) {
				validAngle = TRUE;
			}
			Dto.pos = origPos;
			LOG(log_turnout, 1, ("RMOVE pre @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
			angle += 180.0;
			Dto.angle = angle - GetEndPtAngle(EndPtIndex(curTurnout->endPt,
			                                  (EPINX_T)curTurnoutEp));
			Rotate(&Dto.pos, Dto.rot0, angle);
			LOG(log_turnout, 1, ("RMOVE post @ %0.3fx%0.3f\n", Dto.pos.x, Dto.pos.y));
		}
		FormatCompoundTitle(listLabels, curTurnout->title);
		InfoMessage(_("Angle = %0.3f (%s)"), PutAngle(NormalizeAngle(Dto.angle + 90.0)),
		            message);
		Dto.state = 2;
		return C_CONTINUE;

	case C_RUP:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		Dto.state = 1;
		InfoMessage(
		        _("Left-Drag to place, Ctrl+Left-Drag or Right-Drag to Rotate, Space or Enter to accept, Esc to Cancel"));
		return C_CONTINUE;

	case C_LCLICK:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (curTurnout == NULL) { return C_CONTINUE; }
		if (MyGetKeyState() & WKEY_SHIFT) {
			angle = GetEndPtAngle( EndPtIndex( curTurnout->endPt, (EPINX_T)curTurnoutEp ) );
			curTurnoutEp++;
			if (curTurnoutEp >= (long)curTurnout->endCnt) {
				curTurnoutEp = 0;
			}
			if (Dto.trk == NULL) {
				Dto.angle = NormalizeAngle(Dto.angle + (angle - GetEndPtAngle( EndPtIndex(
				                curTurnout->endPt, (EPINX_T)curTurnoutEp))));
			}
			PlaceTurnout(Dto.place, Dto.trk);
		} else {
			CmdTurnoutAction(C_DOWN, pos);
			CmdTurnoutAction(C_UP, pos);
		}
		return C_CONTINUE;

	case C_REDRAW:
		wSetCursor(mainD.d, defaultCursor);
		if (Dto.state && curTurnout) {
			DrawSegs(&tempD, Dto.pos, Dto.angle,
			         curTurnout->segs, curTurnout->segCnt, trackGauge, selectedColor);
		}
		DrawSegsDA(&tempD, NULL, zero, 0.0, &anchors_da, trackGauge, wDrawColorBlack,
		           0 );
		if (anchors_da.cnt > 0) {
			wSetCursor(mainD.d, wCursorNone);
		}
		if (Dto.state == 2) {
			DrawLine(&tempD, Dto.rot0, Dto.rot1, 0, wDrawColorBlue);
		}
		return C_CONTINUE;

	case C_CANCEL:
		DYNARR_RESET(trkSeg_t, anchors_da);
		Dto.state = 0;
		Dto.trk = NULL;
		/*wHide( newTurn.reg.win );*/
		return C_TERMINATE;

	case C_TEXT:
		if ((action >> 8) != ' ') {
			return C_CONTINUE;
		}
		__attribute__((fallthrough));
	case C_OK:
		DYNARR_RESET(trkSeg_t, anchors_da);
		AddTurnout();
		Dto.state = 0;
		Dto.trk = NULL;
		return C_TERMINATE;

	case C_FINISH:
		DYNARR_RESET(trkSeg_t, anchors_da);
		if (Dto.state != 0 && Dto.trk != NULL) {
			CmdTurnoutAction(C_OK, pos);
		} else {
			CmdTurnoutAction(C_CANCEL, pos);
		}
		return C_TERMINATE;

	case C_CMDMENU:
		menuPos = pos;
		wMenuPopupShow(turnoutPopupM);
		return C_CONTINUE;

	default:
		return C_CONTINUE;
	}
}


#ifdef TURNOUTCMD
static STATUS_T CmdTurnout(
        wAction_t action,
        coOrd pos)
{
	wIndex_t turnoutIndex;
	turnoutInfo_t* turnoutPtr;

	switch (action & 0xFF) {

	case C_START:
		if (turnoutW == NULL) {
			turnoutW = FormCreateDialog(&turnoutPG, MakeWindowTitle(_("Add Fixed-Track")),
			                            NULL, TurnoutOk,
			                            NULL, NULL,
			                            TRUE,
			                            F_RESIZE | F_RECALLSIZE | PD_F_ALT_CANCELLABEL, TurnoutDlgUpdate);
		}
		turnoutIndex = wListGetIndex(turnoutListL);
		turnoutPtr = curTurnout;
		wShow(turnoutW);
		TurnoutChange(CHANGE_PARAMS | CHANGE_SCALE);
		if (curTurnout == NULL) {
			NoticeMessage2(0, MSG_TURNOUT_NO_TURNOUT, _("Ok"), NULL);
			return C_TERMINATE;
		}
		if (turnoutIndex > 0 && turnoutPtr) {
			curTurnout = turnoutPtr;
			wListSetIndex(turnoutListL, turnoutIndex);
			RedrawTurnout( turnoutD.d, NULL, 0, 0 );
		}
		InfoMessage(_("Pick turnout and active End Point, then place on the layout"));
		FormLoadControls(&turnoutPG);
		FormGroupRecord(&turnoutPG);
		SetAllTrackSelect(FALSE);
		return CmdTurnoutAction(action, pos);

	case wActionMove:
		return CmdTurnoutAction(action, pos);

	case C_DOWN:
	case C_RDOWN:
		FormDialogOkActive(&turnoutPG, TRUE);
		if (hideTurnoutWindow) {
			wHide(turnoutW);
		}
		if (((action & 0xFF) == C_DOWN) && (MyGetKeyState() & WKEY_CTRL)) {
			return CmdTurnoutAction(C_RDOWN, pos);        //Convert CTRL into Right
		}
		__attribute__((fallthrough));
	case C_MOVE:
		if (MyGetKeyState() & WKEY_CTRL) {
			return CmdTurnoutAction(C_RMOVE, pos);
		}
		__attribute__((fallthrough));
	case C_RMOVE:
		return CmdTurnoutAction(action, pos);

	case C_UP:
	case C_RUP:
		//if (hideTurnoutWindow) {
		//	wShow(turnoutW);
		//}

		InfoMessage(
		        _("Left-Drag to place, Ctrl+Left-Drag or Right-Drag to Rotate, Space or Enter to accept, Esc to Cancel"));
		if (((action & 0xFF) == C_UP) && (MyGetKeyState() & WKEY_CTRL)) {
			return CmdTurnoutAction(C_RUP, pos);
		}
		return CmdTurnoutAction(action, pos);

	case C_LCLICK:
		CmdTurnoutAction(action, pos);
		HilightEndPt();
		return C_CONTINUE;

	case C_CANCEL:
		wHide(turnoutW);
		return CmdTurnoutAction(action, pos);
	case C_TEXT:
		if (hideTurnoutWindow) {
			wShow(turnoutW);
		}
		CmdTurnoutAction(action, pos);
		return C_CONTINUE;
	case C_OK:
	case C_FINISH:

	case C_CMDMENU:
	case C_REDRAW:

		return CmdTurnoutAction(action, pos);

	default:
		return C_CONTINUE;
	}
}

#endif

/**
 * Event procedure for the hotbar.
 *
 * \param op   IN requested function
 * \param data IN	pointer to info on selected element
 * \param d    IN
 * \param origP IN
 * \return
 */

static char* CmdTurnoutHotBarProc(
        hotBarProc_e op,
        void* data,
        drawCmd_p d,
        coOrd* origP)
{
	turnoutInfo_t* to = (turnoutInfo_t*)data;
	switch (op) {
	case HB_SELECT:		/* new element is selected */
		CmdTurnoutAction(C_FINISH, zero); 		/* finish current operation */
		curTurnout = to;
		DoCommandB(I2VP(
		                   turnoutHotBarCmdInx)); /* continue with new turnout / structure */
		return NULL;
	case HB_LISTTITLE:
		FormatCompoundTitle(listLabels, to->title);
		if (message[0] == '\0') {
			FormatCompoundTitle(listLabels | LABEL_DESCR, to->title);
		}
		return message;
	case HB_BARTITLE:
		FormatCompoundTitle(hotBarLabels << 1, to->title);
		return message;
	case HB_FULLTITLE:
		return to->title;
	case HB_DRAW:
		DrawSegs(d, *origP, 0.0, to->segs, to->segCnt, trackGauge, wDrawColorBlack);
		return NULL;
	}
	return NULL;
}


EXPORT void AddHotBarTurnouts(void)
{
	wIndex_t inx;
	for (inx = 0; inx < turnoutInfo_da.cnt; inx++) {
		turnoutInfo_t* to = turnoutInfo(inx);
		if (!(IsParamValid(to->paramFileIndex) &&
		      to->segCnt > 0 &&
		      (FIT_NONE != CompatibleScale(FIT_TURNOUT, to->scaleInx,
		                                   GetLayoutCurScale())))) {
			continue;
		}
		AddHotBarElement(to->contentsLabel, to->size, to->orig, TRUE, FALSE,
		                 to->barScale, to, CmdTurnoutHotBarProc);
	}
}

/**
 * Handle mouse events for laying track when initiated from hotbar.
 *
 * \param action IN mouse event type
 * \param pos IN mouse position
 * \return    next state of operation
 */

static STATUS_T CmdTurnoutHotBar(
        wAction_t action,
        coOrd pos)
{

	switch (action & 0xFF) {

	case C_START:
		//TurnoutChange( CHANGE_PARAMS|CHANGE_SCALE );
		if (curTurnout == NULL) {
			NoticeMessage2(0, MSG_TURNOUT_NO_TURNOUT, _("Ok"), NULL);
			return C_TERMINATE;
		}
		FormatCompoundTitle(listLabels | LABEL_DESCR, curTurnout->title);
		InfoMessage(_("Place %s and draw into position"), message);
		wIndex_t listIndex = FindListItemByContext(turnoutListL, curTurnout);
		if (listIndex >= 0) {
			turnoutInx = listIndex;
		}
		FormLoadControls(&turnoutPG);
		FormGroupRecord(&turnoutPG);
		return CmdTurnoutAction(action, pos);

	case wActionMove:
		return CmdTurnoutAction(action, pos);

	case C_DOWN:
		if (MyGetKeyState() & WKEY_CTRL) {
			return CmdTurnoutAction(C_RDOWN, pos);
		}
		__attribute__((fallthrough));
	case C_RDOWN:
		return CmdTurnoutAction(action, pos);

	case C_MOVE:
		if (MyGetKeyState() & WKEY_CTRL) {
			return CmdTurnoutAction(C_RMOVE, pos);
		}
		__attribute__((fallthrough));
	case C_RMOVE:
		return CmdTurnoutAction(action, pos);

	case C_UP:
		if (MyGetKeyState() & WKEY_CTRL) {
			return CmdTurnoutAction(C_RUP, pos);
		}
		__attribute__((fallthrough));
	case C_RUP:
		InfoMessage(
		        _("Left-Drag to place, Ctrl+Left-Drag or Right-Drag to Rotate, Space or Enter to accept, Esc to Cancel"));
		return CmdTurnoutAction(action, pos);

	case C_REDRAW:
		return CmdTurnoutAction(action, pos);
	case C_TEXT:
		if ((action >> 8) != ' ') {
			return C_CONTINUE;
		}
		__attribute__((fallthrough));
	case C_OK:
		CmdTurnoutAction(action, pos);
		return C_CONTINUE;

	case C_CANCEL:
		HotBarCancel();
		__attribute__((fallthrough));
	default:
		return CmdTurnoutAction(action, pos);
	}
}

#ifdef TURNOUTCMD

EXPORT void InitCmdTurnout(wMenu_p menu)
{
	turnoutCmdInx = AddMenuButton(menu, CmdTurnout, "cmdNewFixedTrack",
	                              _("Fixed-Track"),
	                              CreateToolbarIconFromResource("turnout.png"), LEVEL0_50,
	                              IC_WANT_MOVE | IC_STICKY | IC_LCLICK | IC_CMDMENU | IC_POPUP2, ACCL_TURNOUT,
	                              NULL);
	turnoutHotBarCmdInx = AddMenuButton(menu, CmdTurnoutHotBar, "cmdTurnoutHotBar",
	                                    "", NULL, LEVEL0_50, IC_WANT_MOVE | IC_STICKY | IC_LCLICK | IC_CMDMENU |
	                                    IC_POPUP2, 0, NULL);
	RegisterChangeNotification(TurnoutPlacementChange);
	RegisterChangeNotification(TurnoutChange);
	FormRegister(&turnoutPG);
	log_turnout = LogFindIndex("turnout");
	log_traverseTurnout = LogFindIndex("traverseTurnout");
	log_suppressCheckPaths = LogFindIndex("suppresscheckpaths");
	log_splitturnout = LogFindIndex("splitturnout");
	if (turnoutPopupM == NULL) {
		turnoutPopupM = MenuRegister("Turnout Rotate");
		AddRotateMenu(turnoutPopupM, TurnoutRotate);
	}
}
#endif

EXPORT void InitTrkTurnout(void)
{
	T_TURNOUT = InitObject(&turnoutCmds);

	/*InitDebug( "Turnout", &debugTurnout );*/
	AddParam("TURNOUT ", ReadTurnoutParam);
}

