/** \file cdraw.c
 * Drawing of geometric elements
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
#include "cbezier.h"
#include "drawgeom.h"
#include "fileio.h"
#include "icons.h"
#include "form.h"
#include "track.h"
#include "tbezier.h"
#include "misc.h"
#include "cselect.h"
#include "cundo.h"
#include "common-ui.h"

static wMenu_p drawModDelMI;
static wMenu_p drawModLinMI;
static wControl_p drawModDel;
static wControl_p drawModSmooth;
static wControl_p drawModVertex;
static wControl_p drawModRound;
static wControl_p drawModriginMode;
static wControl_p drawModPointsMode;
static wControl_p drawModOrigin;
static wControl_p drawModLast;
static wControl_p drawModCenter;
static wControl_p drawModClose;
static wControl_p drawModOpen;
static wControl_p drawModFill;
static wControl_p drawModEmpty;
static wControl_p drawModSolid;
static wControl_p drawModDot;
static wControl_p drawModDash;
static wControl_p drawModDashDot;
static wControl_p drawModDashDotDot;
static wControl_p drawModCenterDot;
static wControl_p drawModPhantom;

/** @logcmd @showrefby `describedraw=n` `cdraw.c` */
int log_describedraw = 0;

static long fontSizeList[] = {
	4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 24, 28, 32, 36,
	40, 48, 56, 64, 72, 80, 90, 100, 120, 140, 160, 180,
	200, 250, 300, 350, 400, 450, 500
};

EXPORT void LoadFontSizeList(
        wControl_p list,
        long curFontSize)
{
	wIndex_t curInx = 0;
	int inx;
	wListClear(list);
	for (inx = 0; inx < COUNT( fontSizeList ); inx++) {
		if ((inx == 0 || curFontSize > fontSizeList[inx - 1]) &&
		    (curFontSize < fontSizeList[inx])) {
			sprintf(message, "%ld", curFontSize);
			curInx = wComboBoxAddValue(list, message, I2VP(curFontSize));
		}
		sprintf(message, "%ld", fontSizeList[inx]);
		wIndex_t inx1 = wComboBoxAddValue(list, message, I2VP(fontSizeList[inx]));
		if (curFontSize == fontSizeList[inx]) {
			curInx = inx1;
		}
	}
	if (curFontSize > fontSizeList[ COUNT( fontSizeList ) - 1]) {
		sprintf(message, "%ld", curFontSize);
		curInx = wComboBoxAddValue(list, message, I2VP(curFontSize));
	}
	wListSetIndex(list, curInx);
	wFlush();
}

/**
 * Round a font size up to the next standard size in the list
 *
 * \param size IN wanted font size
 * \return smallest standard size >= size, or the largest standard size
 */
long GetStandardFontSize(long size)
{
	for (int i = 0; i < COUNT( fontSizeList ); i++) {
		if (fontSizeList[i] >= size) {
			return(fontSizeList[i]);
		}
	}
	return(fontSizeList[COUNT( fontSizeList ) - 1]);
}

EXPORT void UpdateFontSizeList(
        long * fontSizeR,
        wControl_p list,
        wIndex_t listInx )
{
	long largeFontSize;
	wPrefGetInteger( "misc", "large-font-size", &largeFontSize, 500 );

	if ( listInx >= 0 ) {
		*fontSizeR = VP2L( wListGetItemContext( list, listInx ));
	} else {
		wListGetValues( list, message, sizeof message, NULL, NULL );
		if ( message[0] != '\0' ) {
			long fontSize = atol( message );
			if ( fontSize <= 0 ) {
				NoticeMessage( _("Font Size must be > 0"), _("Ok"), NULL );
				sprintf( message, "%ld", *fontSizeR );
				wListSetValue( list, message );
			} else {
				if ( fontSize <= largeFontSize
				     || NoticeMessage( MSG_LARGE_FONT, _("Yes"), _("No") ) > 0 ) {

					if ( fontSize > largeFontSize ) {
						largeFontSize = fontSize;
						wPrefSetInteger( "misc", "large-font-size", largeFontSize );
					}
					*fontSizeR = fontSize;
					/* inform gtkfont dialog from change */
					wSetSelectedFontSize((wFontSize_t)fontSize);
					/*LoadFontSizeList( list, *fontSizeR );*/
				} else {
					sprintf( message, "%ld", *fontSizeR );
					wListSetValue( list, message );
				}
			}
		}
	}
}

/*******************************************************************************
 *
 * DRAW
 *
 */


typedef struct extraDataDraw_t {
	extraDataBase_t base;
	coOrd orig;
	ANGLE_T angle;
	drawLineType_e lineType;
	wIndex_t segCnt;
	trkSeg_t segs[1];
} extraDataDraw_t;

static TRKTYP_T T_DRAW = -1;
static track_p ignoredTableEdge;
static track_p ignoredDraw;


static void ComputeDrawBoundingBox( track_p t )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(t, T_DRAW, extraDataDraw_t);
	coOrd lo, hi;

	GetSegBounds( xx->orig, xx->angle, xx->segCnt, xx->segs, &lo, &hi );
	hi.x += lo.x;
	hi.y += lo.y;
	SetBoundingBox( t, hi, lo );
}


static track_p MakeDrawFromSeg1(
        wIndex_t index,
        coOrd pos,
        ANGLE_T angle,
        trkSeg_p sp )
{
	struct extraDataDraw_t * xx;
	track_p trk;
	if ( sp->type == ' ' ) {
		return NULL;
	}
	if (sp->type == SEG_BEZLIN) {
		trk = NewBezierLine(sp->u.l.pos, NULL, 0, sp->color, sp->lineWidth);
		trkSeg_p spb = &DYNARR_N(trkSeg_t, sp->bezSegs, 0);
		FixUpBezierSegs(spb, sp->bezSegs.cnt);
		MoveBezier(trk, pos);
		RotateBezier(trk, pos, angle);
		return trk;
	}
	trk = NewTrack( index, T_DRAW, 0, sizeof *xx );
	xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	xx->orig = pos;
	xx->angle = angle;
	xx->segCnt = 1;
	xx->lineType = DRAWLINESOLID;
	memcpy( xx->segs, sp, sizeof *(trkSeg_p)0 );

	if (xx->segs[0].type == SEG_POLY ||
	    xx->segs[0].type == SEG_FILPOLY ) {
		xx->segs[0].u.p.pts = (pts_t*)MyMalloc( (sp->u.p.cnt) * sizeof (pts_t) );
		memcpy(xx->segs[0].u.p.pts, sp->u.p.pts, sp->u.p.cnt * sizeof (pts_t) );
	}
	if (xx->segs[0].type == SEG_TEXT) {
		xx->segs[0].u.t.string = MyStrdup(sp->u.t.string);
	}
	ComputeDrawBoundingBox( trk );
	return trk;
}

EXPORT track_p MakeDrawFromSeg(
        coOrd pos,
        ANGLE_T angle,
        trkSeg_p sp )
{
	return MakeDrawFromSeg1( 0, pos, angle, sp );
}

int SliceCuts(ANGLE_T a, DIST_T radius)
{
	double Error = 0.05;
	double Error_angle = acos(1-(Error/fabs(radius)));
	if (Error_angle <0.0001) { return 0; }
	return (int)(floor(D2R(a)/(2*Error_angle)));
}

/* Only straight, curved and PolyLine */
EXPORT track_p MakePolyLineFromSegs(
        coOrd pos,
        ANGLE_T angle,
        dynArr_t * segsArr)
{
	struct extraDataDraw_t * xx;
	track_p trk;
	trk = NewTrack( 0, T_DRAW, 0, sizeof *xx );
	xx = GET_EXTRA_DATA( trk, T_DRAW, extraDataDraw_t );
	xx->orig = pos;
	xx->angle = angle;
	xx->lineType = DRAWLINESOLID;
	xx->segCnt = 1;
	xx->segs[0].type = SEG_POLY;
	xx->segs[0].lineWidth = 0;
	xx->segs[0].u.p.polyType = POLYLINE;
	xx->segs[0].color = wDrawColorBlack;
	coOrd last;
	BOOL_T first = TRUE;
	int cnt = 0;
	for (int i=0; i<segsArr->cnt; i++) {
		trkSeg_p sp = &DYNARR_N(trkSeg_t,*segsArr,i);
		if (sp->type == SEG_BEZLIN || sp->type == SEG_BEZTRK ) {
			for (int j=0; j<sp->bezSegs.cnt; j++) {
				trkSeg_p spb = &DYNARR_N(trkSeg_t,sp->bezSegs,j);
				if (spb->type == SEG_STRLIN || spb->type == SEG_STRTRK) {
					if (!first && IsClose(FindDistance(spb->u.l.pos[0], last))) {
						cnt++;
					} else {
						cnt=cnt+2;
					}
					last = spb->u.l.pos[1];
					first = FALSE;
				} else if (spb->type == SEG_CRVLIN || spb->type == SEG_CRVTRK) {
					coOrd this;
					if (spb->u.c.radius >= 0.0) {
						Translate(&this, spb->u.c.center, spb->u.c.a0, fabs(spb->u.c.radius));
					} else {
						Translate(&this, spb->u.c.center, spb->u.c.a0+spb->u.c.a1,
						          fabs(spb->u.c.radius));
					}
					if (first || !IsClose(FindDistance(this, last))) {
						cnt++;									//Add first point
					}
					cnt += 1 + SliceCuts(spb->u.c.a1,spb->u.c.radius);
					if (spb->u.c.radius >= 0.0) {
						Translate(&last, spb->u.c.center, spb->u.c.a0+spb->u.c.a1,
						          fabs(spb->u.c.radius));
					} else {
						Translate(&last, spb->u.c.center, spb->u.c.a0, fabs(spb->u.c.radius));
					}
					first = FALSE;
				}
			}
		} else if (sp->type == SEG_STRLIN || sp->type == SEG_STRTRK) {
			if (!first && IsClose(FindDistance(sp->u.l.pos[0], last))) {
				cnt++;
			} else {
				cnt=cnt+2;
			}
			last = sp->u.l.pos[1];
			first = FALSE;
		} else if (sp->type == SEG_CRVLIN || sp->type == SEG_CRVTRK) {
			coOrd this;
			if (sp->u.c.radius >= 0.0) {
				Translate(&this, sp->u.c.center, sp->u.c.a0, fabs(sp->u.c.radius));
			} else {
				Translate(&this, sp->u.c.center, sp->u.c.a0+sp->u.c.a1, fabs(sp->u.c.radius));
			}
			if (first || !IsClose(FindDistance(this, last))) {
				cnt++;									//Add first point
			}
			cnt += 1+ SliceCuts(sp->u.c.a1,sp->u.c.radius);
			if (sp->u.c.radius >= 0.0) {
				Translate(&last, sp->u.c.center, sp->u.c.a0+sp->u.c.a1, fabs(sp->u.c.radius));
			} else {
				Translate(&last, sp->u.c.center, sp->u.c.a0, fabs(sp->u.c.radius));
			}
			first = FALSE;
		} else if (sp->type == SEG_POLY) {
			if (!first && IsClose(FindDistance(sp->u.p.pts[0].pt, last))) {
				cnt = cnt + sp->u.p.cnt-1;
			} else {
				cnt = cnt + sp->u.p.cnt;
			}
			last = sp->u.p.pts[sp->u.p.cnt-1].pt;
			first = FALSE;
		}
	}
	xx->segs[0].u.p.cnt = cnt;
	xx->segs[0].u.p.pts = (pts_t*)MyMalloc( (cnt) * sizeof (pts_t) );
	first = TRUE;
	int j =0;
	for (int i=0; i<segsArr->cnt; i++) {
		trkSeg_p sp = &DYNARR_N(trkSeg_t,*segsArr,i);
		if (sp->type == SEG_BEZLIN || sp->type == SEG_BEZTRK ) {
			for (int l=0; l<sp->bezSegs.cnt; l++) {
				trkSeg_p spb = &DYNARR_N(trkSeg_t,sp->bezSegs,l);
				if (spb->type == SEG_STRLIN || spb->type == SEG_STRTRK) {
					if (first || !IsClose(FindDistance(spb->u.l.pos[0], last))) {
						xx->segs[0].u.p.pts[j].pt = spb->u.l.pos[0];
						xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
						j++;
					}
					xx->segs[0].u.p.pts[j].pt = spb->u.l.pos[1];
					xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
					last = xx->segs[0].u.p.pts[j].pt;
					j ++;
					first = FALSE;
				}
				if (spb->type == SEG_CRVLIN || spb->type == SEG_CRVTRK) {
					coOrd this;
					if (spb->u.c.radius>=0.0) {
						Translate(&this, spb->u.c.center, spb->u.c.a0, fabs(spb->u.c.radius));
					} else {
						Translate(&this, spb->u.c.center, spb->u.c.a0+spb->u.c.a1,
						          fabs(spb->u.c.radius));
					}
					if (first || !IsClose(FindDistance(this, last))) {
						xx->segs[0].u.p.pts[j].pt= this;
						xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
						j++;
					}
					int slices = SliceCuts(spb->u.c.a1,spb->u.c.radius);
					for (int k=1; k<slices; k++) {
						if (spb->u.c.radius>=0.0) {
							Translate(&xx->segs[0].u.p.pts[j].pt, spb->u.c.center,
							          spb->u.c.a0+(k*(spb->u.c.a1/(slices))), fabs(spb->u.c.radius));
						} else {
							Translate(&xx->segs[0].u.p.pts[j].pt, spb->u.c.center,
							          spb->u.c.a0+((slices-k)*(spb->u.c.a1/(slices))), fabs(spb->u.c.radius));
						}
						xx->segs[0].u.p.pts[j].pt_type = wPolyLineSmooth;
						j++;
					}
					if (spb->u.c.radius>=0.0) {
						Translate(&xx->segs[0].u.p.pts[j].pt, spb->u.c.center, spb->u.c.a0+spb->u.c.a1,
						          fabs(spb->u.c.radius));
					} else {
						Translate(&xx->segs[0].u.p.pts[j].pt, spb->u.c.center, spb->u.c.a0,
						          fabs(spb->u.c.radius));
					}

					xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
					last = xx->segs[0].u.p.pts[j].pt;
					j++;
					first = FALSE;
				}
			}
		}
		if (sp->type == SEG_STRLIN || sp->type == SEG_STRTRK) {
			if (first || !IsClose(FindDistance(sp->u.l.pos[0], last))) {
				xx->segs[0].u.p.pts[j].pt = sp->u.l.pos[0];
				xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
				j++;
			}
			xx->segs[0].u.p.pts[j].pt = last = sp->u.l.pos[1];
			xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
			last = xx->segs[0].u.p.pts[j].pt;
			j++;
			first = FALSE;
		}
		if (sp->type == SEG_CRVLIN || sp->type == SEG_CRVTRK) {
			coOrd this;
			if (sp->u.c.radius>0) {
				Translate(&this, sp->u.c.center, sp->u.c.a0, fabs(sp->u.c.radius));
			} else {
				Translate(&this, sp->u.c.center, sp->u.c.a0+sp->u.c.a1, fabs(sp->u.c.radius));
			}
			if (first || !IsClose(FindDistance(this, last))) {
				xx->segs[0].u.p.pts[j].pt= this;
				xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
				j++;
			}
			int slices = SliceCuts(sp->u.c.a1,sp->u.c.radius);

			for (int k=1; k<slices; k++) {
				if (sp->u.c.radius>0) {
					Translate(&xx->segs[0].u.p.pts[j].pt, sp->u.c.center,
					          sp->u.c.a0+(k*(sp->u.c.a1/(slices))), fabs(sp->u.c.radius));
				} else {
					Translate(&xx->segs[0].u.p.pts[j].pt, sp->u.c.center,
					          sp->u.c.a0+((slices-k)*(sp->u.c.a1/(slices))), fabs(sp->u.c.radius));
				}
				xx->segs[0].u.p.pts[j].pt_type = wPolyLineSmooth;
				j++;
			}
			if (sp->u.c.radius>0) {
				Translate(&xx->segs[0].u.p.pts[j].pt, sp->u.c.center, sp->u.c.a0+sp->u.c.a1,
				          fabs(sp->u.c.radius));
			} else {
				Translate(&xx->segs[0].u.p.pts[j].pt, sp->u.c.center, sp->u.c.a0,
				          fabs(sp->u.c.radius));
			}

			xx->segs[0].u.p.pts[j].pt_type = wPolyLineStraight;
			last = xx->segs[0].u.p.pts[j].pt;
			j++;
			first = FALSE;
		}
		if (sp->type == SEG_POLY) {
			if (first || !IsClose(FindDistance(sp->u.p.pts[0].pt, last))) {
				xx->segs[0].u.p.pts[j] = sp->u.p.pts[0];
				j++;
			}
			memcpy(&xx->segs[0].u.p.pts[j],&sp->u.p.pts[1],
			       (sp->u.p.cnt-1) * sizeof (pts_t));
			last = xx->segs[0].u.p.pts[sp->u.p.cnt-1].pt;
			j +=sp->u.p.cnt-1;
			first = FALSE;
		}
		CHECK(j<=cnt);
	}
	xx->segs[0].u.p.cnt = j;

	if (IsClose(FindDistance(xx->segs[0].u.p.pts[0].pt,
	                         xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1].pt))) {
		xx->segs[0].u.p.polyType = FREEFORM;
		xx->segs[0].u.p.cnt = xx->segs[0].u.p.cnt-1;
	}

	ComputeDrawBoundingBox( trk );
	return trk;
}


static dynArr_t anchors_da;
#define anchors(N) DYNARR_N(trkSeg_t,anchors_da,N)

static void CreateOriginAnchor(coOrd origin, wBool_t trans_selected)
{
	double d = tempD.scale*0.15;
	DYNARR_APPEND(trkSeg_t,anchors_da,2);
	int i = anchors_da.cnt-1;
	coOrd p0,p1;
	Translate(&p0,origin,0,d*4);
	Translate(&p1,origin,0,-d*4);
	anchors(i).type = SEG_STRLIN;
	anchors(i).u.l.pos[0] = p0;
	anchors(i).u.l.pos[1] = p1;
	anchors(i).color = wDrawColorBlue;
	anchors(i).lineWidth = 0;
	DYNARR_APPEND(trkSeg_t,anchors_da,1);
	Translate(&p0,origin,90,d*4);
	Translate(&p1,origin,90,-d*4);
	i = anchors_da.cnt-1;
	anchors(i).type = SEG_STRLIN;
	anchors(i).u.l.pos[0] = p0;
	anchors(i).u.l.pos[1] = p1;
	anchors(i).color = wDrawColorBlue;
	anchors(i).lineWidth = 0;
}

EXPORT void DrawOriginAnchor(track_p trk)
{
	if (!trk || GetTrkType(trk) != T_DRAW) { return; }
	const struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW,
	                                    extraDataDraw_t);
	if ((xx->orig.x != 0.0) || (xx->orig.y !=0.0) ) {
		DYNARR_RESET(trkSeg_t,anchors_da);
		CreateOriginAnchor(xx->orig,FALSE);
		DrawSegsDA(&tempD, NULL, zero, 0.0, &anchors_da, trackGauge, wDrawColorBlue, 0);
	}
}



static DIST_T DistanceDraw( track_p t, coOrd * p )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(t, T_DRAW, extraDataDraw_t);
	if ( ignoredTableEdge == t && xx->segs[0].type == SEG_TBLEDGE ) {
		return DIST_INF;
	}
	if ( ignoredDraw == t ) {
		return DIST_INF;
	}
	return DistanceSegs( xx->orig, xx->angle, xx->segCnt, xx->segs, p, NULL );
}


static struct {
	coOrd endPt[4];
	coOrd origin;
	coOrd oldOrigin;
	coOrd oldE0;
	coOrd oldE1;
	FLOAT_T length;
	FLOAT_T height;
	FLOAT_T width;
	coOrd center;
	DIST_T radius;
	ANGLE_T angle0;
	ANGLE_T angle1;
	ANGLE_T angle;
	ANGLE_T rotate_angle;
	ANGLE_T oldAngle;
	long pointCount;
	LWIDTH_T lineWidth;
	// boxed, filled, open, lock_origin and pivot are bound to Describe
	// toggles and a radio (DESC_BOXED, DESC_PIVOT), which read and write a
	// long. As BOOL_T/descPivot_t each store also zeroed the next field:
	// changing Filled cleared Open, the pivot cleared fontSizeInx
	// (Development Issues #50).
	long boxed;
	long filled;
	long open;
	long lock_origin;
	wDrawColor color;
	wDrawColor bg_color;
	wIndex_t benchChoice;
	wIndex_t benchOrient;
	wIndex_t dimenSize;
	long pivot;			// a descPivot_t; see boxed above
	wIndex_t fontSizeInx;
	char text[STR_HUGE_SIZE];
	unsigned int layer;
	wIndex_t lineType;
} drawData;
typedef enum { E0, E1, PP, CE, AL, LA, A1, A2, RD, LN, HT, WT, PV, VC, LW, LT, CO, BG, BX, FL, OP, BE, OR, DS, TP, TA, TS, TX, LK, OI, RA, LY, END } drawDesc_e;

#define xE0 { .type = DESC_POS, .label = N_("End Pt 1: X,Y"), .valueP = &drawData.endPt[0] }
#define xE1 { .type = DESC_POS, .label = N_("End Pt 2: X,Y"), .valueP = &drawData.endPt[1] }
#define xPP  { .type = DESC_POS, .label = N_("First Point: X,Y"), .valueP = &drawData.endPt[0] }
#define xCE { .type = DESC_POS, .label = N_("Center: X,Y"), .valueP = &drawData.center }
#define xAL { .type = DESC_FLOAT, .label = N_("Angular Length"), .valueP = &drawData.angle }
#define xLA  { .type = DESC_FLOAT, .label = N_("Line Angle"), .valueP = &drawData.angle }
#define xA1 { .type = DESC_ANGLE, .label = N_("CCW Angle"), .valueP = &drawData.angle0 }
#define xA2 { .type = DESC_ANGLE, .label = N_("CW Angle"), .valueP = &drawData.angle1 }
#define xRD { .type = DESC_DIM, .label = N_("Radius"), .valueP = &drawData.radius }
#define xLN { .type = DESC_DIM, .label = N_("Length"), .valueP = &drawData.length }
#define xHT { .type = DESC_DIM, .label = N_("Height"), .valueP = &drawData.height }
#define xWT { .type = DESC_DIM, .label = N_("Width"), .valueP = &drawData.width }
#define xPV { .type = DESC_PIVOT, .label = N_("Pivot"), .valueP = &drawData.pivot }
#define xVC { .type = DESC_LONG, .label = N_("Point Count"), .valueP = &drawData.pointCount }
#define xLW { .type = DESC_DIM, .label = N_("Line Width"), .valueP = &drawData.lineWidth }
#define xLT { .type = DESC_LIST, .label = N_("Line Type"), .valueP = &drawData.lineType }
#define xCO { .type = DESC_COLOR, .label = N_("Color"), .valueP = &drawData.color }
#define xBG { .type = DESC_COLOR, .label = N_("Bg Color"), .valueP = &drawData.bg_color }
#define xBX { .type = DESC_BOXED, .label = N_("Boxed"), .valueP = &drawData.boxed }
#define xFL { .type = DESC_BOXED, .label = N_("Filled"), .valueP = &drawData.filled }
#define xOP { .type = DESC_BOXED, .label = N_("Open End"), .valueP = &drawData.open }
#define xBE { .type = DESC_LIST, .label = N_("Lumber"), .valueP = &drawData.benchChoice }
#define xOR { .type = DESC_LIST, .label = N_("Orientation"), .valueP = &drawData.benchOrient }
#define xDS { .type = DESC_LIST, .label = N_("Size"), .valueP = &drawData.dimenSize }
#define xTP { .type = DESC_POS, .label = N_("Text Origin: X,Y"), .valueP = &drawData.endPt[0] }
#define xTA { .type = DESC_FLOAT, .label = N_("Text Angle"), .valueP = &drawData.angle }
#define xTS { .type = DESC_EDITABLELIST, .label = N_("Font Size"), .valueP = &drawData.fontSizeInx }
#define xTX { .type = DESC_TEXT, .label = N_("Text"), .valueP = &drawData.text }
#define xLK { .type = DESC_BOXED, .label = N_("Lock To Origin"), .valueP = &drawData.lock_origin}
#define xOI { .type = DESC_POS, .label = N_("Rot Origin: X,Y"), .valueP = &drawData.origin }
#define xRA { .type = DESC_FLOAT, .label = N_("Rotate By"), .valueP = &drawData.rotate_angle }
#define xLY { .type = DESC_LAYER, .label = N_("Layer"), .valueP = &drawData.layer }
#define xEND { .type = DESC_NULL }

static int drawSegInx;

#define UNREORIGIN( Q, P, A, O ) { \
		(Q) = (P); \
		(Q).x -= (O).x; \
		(Q).y -= (O).y; \
		if ( (A) != 0.0 ) \
			Rotate( &(Q), zero, -(A) ); \
		}

/*
 * Notes -
 *
 * In V5.1, Origin was always {0,0} and Angle 0.0 after editing a Draw object.
 * This did not allow for the use of the objects in other contexts (such as Signal Arms).
 *
 * In V5.2 -
 *
 * OI - Origin will be adjusted if it is locked to remain relative to the end point - this equally applies when moving the object points.
 * If not locked, the object points will be set relative to the new origin value,
 * so that the object remains at the same place as the user specifies.
 * If the edit starts with origin {0,0}, it will be set unlocked, otherwise set locked.
 *
 * RA - Rotate By Angle will only be active if the Origin is locked.
 * It will be set to 0.0 whenever the object is modified.
 *
 * At the end of the operations, the points of the objects will be rotated so that
 * rotated and adjusted so they don't need rotation to lie where the user left them.
 *
 */

static descData_p curDescData = NULL;
static drawDesc_e * curDescMap = NULL;
static int curDescCnt = 0;
static int DrawDescInvMap( drawDesc_e drawDescInx )
{
	CHECK( curDescMap );
	for ( int inx = 0; inx < curDescCnt; inx++ ) {
		if ( curDescMap[ inx ] == drawDescInx ) {
			return inx;
		}
	}
	printf( "DrawDescInxMap drawDescInx %d not found\n", drawDescInx );
	return -1;
}

static void DrawDescSetMode(
        drawDesc_e inx0,
        int mode )
{
	int inx1 = DrawDescInvMap(inx0 );
	if ( inx1 >= 0 ) {
		curDescData[inx1].mode |= mode;
	}
}

static wControl_p DrawDescGetControl(
        drawDesc_e inx0 )
{
	int inx1 = DrawDescInvMap(inx0);
	if ( inx1 >= 0 ) {
		return curDescData[inx1].control0;
	}
	return NULL;
}

static void UpdateDraw( track_p trk, int drawDescInx, descData_p descUpd,
                        BOOL_T final )
{
	struct extraDataDraw_t *xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	trkSeg_p segPtr;
	long fontSize;

	LOG( log_describedraw, 1, ( "DrawUpdate %d %s\n", drawDescInx,
	                            final?"FINAL":"" ) );
//	printf( "UpdateDraw inx:%d type:%d label:%s mode:%d%s\n", inx, descUpd->type, descUpd->label, descUpd->mode, final?" FINAL":"" );
	if ( drawSegInx==-1 ) {
		return;
	}
	segPtr = &xx->segs[drawSegInx];
	// drawDescInx == -1 means the Describe dialog is finishing (Done, or another
	// object clicked) -- distinct from drawSegInx above. Do NOT add a
	// `segPtr->type != SEG_TEXT` guard ahead of the switch below: it handles field
	// commits for every drawn-object type (SEG_STRLIN/SEG_DIMLIN/SEG_BENCH/...), not
	// just text. A prior "cleanup" (SF #664, Hg r6798) hoisted such a guard out of
	// this -1-only branch to run unconditionally, which silently broke Describe-field
	// commits for every non-text object (GTK3 issue #26).
	int inx;
	if ( drawDescInx == -1 ) {
		// The multi-line text widget only sets its "changed" flag, it never fires
		// the per-field callback, so text edits are only ever committed here.
		if ( segPtr->type != SEG_TEXT || DrawDescGetControl(TX) == NULL ) {
			return;
		}
		inx = TX;
	} else {
		CHECK( drawDescInx >= 0 && drawDescInx < curDescCnt );
		inx = curDescMap[drawDescInx];
	}

	UndrawNewTrack( trk );
	coOrd pt;
	coOrd off;
	switch ( inx ) {
	case LW:
		segPtr->lineWidth = drawData.lineWidth;
		break;
	case CO:
		segPtr->color = drawData.color;
		break;
	case BG:
		segPtr->bg_color = drawData.bg_color;
		segPtr->u.t.filled = drawData.filled = TRUE;
		DrawDescSetMode(FL, DESC_CHANGE);
		break;
	case E0:
	case E1:
		if ( inx == E0 ) {
			coOrd e0Off;
			e0Off.x = drawData.endPt[0].x - drawData.oldE0.x;
			e0Off.y = drawData.endPt[0].y - drawData.oldE0.y;
			switch(segPtr->type) {					//E0 does not alter length - translates
			case SEG_STRLIN:
			case SEG_DIMLIN:
			case SEG_BENCH:
			case SEG_TBLEDGE:
				UNREORIGIN( segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig );
				drawData.endPt[1].x = e0Off.x+drawData.endPt[1].x;
				drawData.endPt[1].y = e0Off.y+drawData.endPt[1].y;
				UNREORIGIN( segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case SEG_CRVLIN:
			case SEG_FILCRCL:
				UNREORIGIN( segPtr->u.c.center, drawData.endPt[0], 0.0, xx->orig );
				break;
			case SEG_POLY:
			case SEG_FILPOLY:
				break;  //Note not used by POLYGONS
			default:;
			}
		} else {
			UNREORIGIN( segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
		}
		drawData.length = FindDistance( drawData.endPt[0], drawData.endPt[1] );
		DrawDescSetMode(LN, DESC_CHANGE);
		break;
	case OI: ;
		off.x = drawData.origin.x-xx->orig.x;
		off.y = drawData.origin.y-xx->orig.y;
		xx->orig = drawData.origin;
		if (!drawData.lock_origin)  {  //Move the points so that the object is not moved
			switch(segPtr->type) {
			case SEG_POLY:
			case SEG_FILPOLY:
				for (int i=0; i<segPtr->u.p.cnt; i++) {
					UNREORIGIN( segPtr->u.p.pts[i].pt, segPtr->u.p.pts[i].pt, 0.0, off );
				}
				break;
			case SEG_STRLIN:
			case SEG_DIMLIN:
			case SEG_BENCH:
			case SEG_TBLEDGE:
				for (int i=0; i<2; i++) {
					UNREORIGIN( segPtr->u.l.pos[i], segPtr->u.l.pos[i], 0.0, off );
				}
				break;
			case SEG_CRVLIN:
			case SEG_FILCRCL:
				UNREORIGIN( segPtr->u.c.center, segPtr->u.c.center, 0.0, off );
				break;
			case SEG_TEXT:
				UNREORIGIN( segPtr->u.t.pos, segPtr->u.t.pos, 0.0, off );
				__attribute__((fallthrough));
			default:;
			}
		} else {
			switch(segPtr->type) {
			case SEG_STRLIN:
			case SEG_DIMLIN:
			case SEG_BENCH:
			case SEG_TBLEDGE:
				REORIGIN( drawData.endPt[0], segPtr->u.l.pos[0], 0.0, xx->orig );
				REORIGIN( drawData.endPt[1], segPtr->u.l.pos[1], 0.0, xx->orig );
				DrawDescSetMode(E0, DESC_CHANGE);
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case SEG_CRVLIN:
			case SEG_FILCRCL:
				REORIGIN( drawData.center, segPtr->u.c.center, 0.0, xx->orig );
				DrawDescSetMode(CE, DESC_CHANGE);
				break;
			case SEG_TEXT:
				REORIGIN( drawData.endPt[0], segPtr->u.t.pos, 0.0, xx->orig );
				DrawDescSetMode(TP, DESC_CHANGE);
				break;
			case SEG_POLY:
			case SEG_FILPOLY:
				REORIGIN(drawData.endPt[0], segPtr->u.p.pts[0].pt, 0.0, xx->orig);
				DrawDescSetMode(PP, DESC_CHANGE);
				break;
			default:;
			}
		}
		break;
	case HT:
	case WT:
		if ((segPtr->type == SEG_POLY) || (segPtr->type == SEG_FILPOLY)) {
			if (segPtr->u.p.polyType == RECTANGLE) {
				if (inx == HT) {
					ANGLE_T angle = NormalizeAngle(FindAngle(drawData.endPt[0],drawData.endPt[3]));
					Translate( &drawData.endPt[3], drawData.endPt[0], angle, drawData.height);
					UNREORIGIN( segPtr->u.p.pts[3].pt, drawData.endPt[3], xx->angle, xx->orig );
					Translate( &drawData.endPt[2], drawData.endPt[1], angle, drawData.height);
					UNREORIGIN( segPtr->u.p.pts[2].pt, drawData.endPt[2], xx->angle, xx->orig );
				} else {
					ANGLE_T angle = NormalizeAngle(FindAngle(drawData.endPt[0],drawData.endPt[1]));;
					Translate( &drawData.endPt[1], drawData.endPt[0], angle, drawData.width);
					UNREORIGIN( segPtr->u.p.pts[1].pt, drawData.endPt[1], xx->angle, xx->orig );
					Translate( &drawData.endPt[2], drawData.endPt[3], angle, drawData.width);
					UNREORIGIN( segPtr->u.p.pts[2].pt, drawData.endPt[2], xx->angle, xx->orig );
				}
			}
		}
		break;
	case RA:  //Only applies if "Lock" has been set
		if (drawData.lock_origin) {
			ANGLE_T angle = NormalizeAngle(drawData.rotate_angle);
			switch(segPtr->type) {
			case SEG_POLY:
			case SEG_FILPOLY:
				for (int i=0; i<segPtr->u.p.cnt; i++) {
					UNREORIGIN(pt, segPtr->u.p.pts[i].pt, angle, drawData.origin);
					REORIGIN(segPtr->u.p.pts[i].pt, pt, 0.0, drawData.origin);
					if (i == 0) { drawData.endPt[0] = pt; }
				}
				DrawDescSetMode(PP, DESC_CHANGE);
				break;
			case SEG_CRVLIN:;
				coOrd end0, end1;
				Translate(&end0,segPtr->u.c.center,segPtr->u.c.a0,segPtr->u.c.radius);
				Translate(&end1,segPtr->u.c.center,segPtr->u.c.a0+segPtr->u.c.a1,
				          segPtr->u.c.radius);
				REORIGIN(drawData.center, segPtr->u.c.center, angle, drawData.origin);
				REORIGIN(end0, end0, angle, drawData.origin);
				REORIGIN(end1, end1, angle, drawData.origin);
				segPtr->u.c.a0 = drawData.angle0 = FindAngle( drawData.center, end0);
				drawData.angle1 = FindAngle( drawData.center, end1);
				UNREORIGIN(segPtr->u.c.center,drawData.center,0.0,drawData.origin);
				DrawDescSetMode(CE, DESC_CHANGE);
				DrawDescSetMode(A1, DESC_CHANGE);
				__attribute__((fallthrough));
			case SEG_FILCRCL:
				REORIGIN(drawData.center, segPtr->u.c.center, angle,
				         drawData.origin);  //Remove angle
				UNREORIGIN(segPtr->u.c.center, drawData.center, 0.0, drawData.origin);
				DrawDescSetMode(CE, DESC_CHANGE);
				break;
			case SEG_STRLIN:
			case SEG_DIMLIN:
			case SEG_BENCH:
			case SEG_TBLEDGE:
				for (int i=0; i<2; i++) {
					REORIGIN( drawData.endPt[i], segPtr->u.l.pos[i], angle, drawData.origin );
					UNREORIGIN( segPtr->u.l.pos[i], drawData.endPt[i], 0.0, drawData.origin );
				}
				DrawDescSetMode(E0, DESC_CHANGE);
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case SEG_TEXT:;
				coOrd tp;
				REORIGIN( tp, segPtr->u.t.pos, angle, drawData.origin );
				UNREORIGIN( segPtr->u.t.pos, tp, 0.0, drawData.origin );
				drawData.endPt[0] = tp;
				drawData.angle = segPtr->u.t.angle += angle;
				DrawDescSetMode(TA, DESC_CHANGE);
				DrawDescSetMode(TP, DESC_CHANGE);
				break;
			default:;
			}
		}
		xx->angle = drawData.rotate_angle = 0.0;
		if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_CHANGE|DESC_RO); }
		DrawDescSetMode(RA, DESC_CHANGE);
		break;
	case AL:  //Uses Pivot Point
	case LA:;
		ANGLE_T angle = NormalizeAngle(drawData.angle);
		switch(segPtr->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			break;			//Doesn't Use
		case SEG_CRVLIN:  //Uses as swept angle
			switch ( drawData.pivot ) {
			case DESC_PIVOT_FIRST:
				segPtr->u.c.a1 = drawData.angle;
				drawData.angle1 = NormalizeAngle( drawData.angle0+segPtr->u.c.a1 );
				DrawDescSetMode(A2, DESC_CHANGE);
				break;
			case DESC_PIVOT_SECOND:
				segPtr->u.c.a0 = NormalizeAngle( segPtr->u.c.a1+segPtr->u.c.a0-drawData.angle);
				segPtr->u.c.a1 = drawData.angle;
				drawData.angle0 = NormalizeAngle( segPtr->u.c.a0 );
				drawData.angle1 = NormalizeAngle( drawData.angle0+segPtr->u.c.a1 );
				DrawDescSetMode(A1, DESC_CHANGE);
				DrawDescSetMode(A2, DESC_CHANGE);
				break;
			case DESC_PIVOT_MID:
				segPtr->u.c.a0 = NormalizeAngle( segPtr->u.c.a0+segPtr->u.c.a1/2.0
				                                 -drawData.angle/2.0);
				segPtr->u.c.a1 = drawData.angle;
				drawData.angle0 = NormalizeAngle( segPtr->u.c.a0 );
				drawData.angle1 = NormalizeAngle( drawData.angle0+segPtr->u.c.a1 );
				DrawDescSetMode(A1, DESC_CHANGE);
				DrawDescSetMode(A2, DESC_CHANGE);
				break;
			default:
				break;
			}
			drawData.length = 2*M_PI*segPtr->u.c.radius*segPtr->u.c.a1/360;
			DrawDescSetMode(LN, DESC_CHANGE|DESC_RO);
			break;
		case SEG_FILCRCL:
			break;			//Doesn't Use
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			switch ( drawData.pivot ) {
			case DESC_PIVOT_FIRST:
				Translate(&drawData.endPt[1],drawData.endPt[0],angle,drawData.length);
				UNREORIGIN(segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case DESC_PIVOT_MID:;
				coOrd middle;
				middle.x = (drawData.endPt[1].x+drawData.endPt[0].x)/2;
				middle.y = (drawData.endPt[1].y+drawData.endPt[0].y)/2;
				Translate(&drawData.endPt[0],middle,NormalizeAngle(angle+180),
				          drawData.length/2);
				Translate(&drawData.endPt[1],middle,angle,drawData.length/2);
				UNREORIGIN(segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig );
				UNREORIGIN(segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
				DrawDescSetMode(E0, DESC_CHANGE);
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case DESC_PIVOT_SECOND:
				Translate(&drawData.endPt[0],drawData.endPt[1],NormalizeAngle(angle+180),
				          drawData.length);
				UNREORIGIN(segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig );
				DrawDescSetMode(E0, DESC_CHANGE);
				break;
			default:
				break;
			}
			break;
		case SEG_TEXT:
			break; //Doesn't Use
		default:;
		}
		break;
	case LN:
		if ( drawData.length <= minLength ) {
			ErrorMessage( MSG_OBJECT_TOO_SHORT );
			// Show the length again. Only a curve has u.c: for a line, its
			// fields hold the end points (Development Issues #75).
			if ( segPtr->type == SEG_CRVLIN ) {
				drawData.length = fabs(segPtr->u.c.radius)*2*M_PI*segPtr->u.c.a1/360.0;
			} else {
				drawData.length = FindDistance( drawData.endPt[0], drawData.endPt[1] );
			}
			DrawDescSetMode(LN, DESC_CHANGE);
			break;
		}
		if ( segPtr->type != SEG_CRVLIN  ) {
			switch ( drawData.pivot ) {
			case DESC_PIVOT_FIRST:
				Translate( &drawData.endPt[1], drawData.endPt[0], drawData.angle,
				           drawData.length );
				UNREORIGIN( segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			case DESC_PIVOT_SECOND:
				Translate( &drawData.endPt[0], drawData.endPt[1], drawData.angle+180.0,
				           drawData.length );
				UNREORIGIN( segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig );
				DrawDescSetMode(E0, DESC_CHANGE);
				break;
			case DESC_PIVOT_MID: {
				coOrd mid;
				mid.x = (drawData.endPt[0].x+drawData.endPt[1].x)/2.0;
				mid.y = (drawData.endPt[0].y+drawData.endPt[1].y)/2.0;
				Translate( &drawData.endPt[0], mid, drawData.angle+180.0, drawData.length/2.0 );
				Translate( &drawData.endPt[1], mid, drawData.angle, drawData.length/2.0 );
				UNREORIGIN( segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig );
				UNREORIGIN( segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig );
				DrawDescSetMode(E0, DESC_CHANGE);
				DrawDescSetMode(E1, DESC_CHANGE);
				break;
			}
			default:
				break;
			}
		}
		break;
	case CE:
		UNREORIGIN( segPtr->u.c.center, drawData.center, 0.0, xx->orig );
		break;
	case RD:
		if ( drawData.pivot == DESC_PIVOT_FIRST ) {
			Translate( &segPtr->u.c.center, segPtr->u.c.center, segPtr->u.c.a0,
			           segPtr->u.c.radius-drawData.radius );
		} else if ( drawData.pivot == DESC_PIVOT_SECOND ) {
			Translate( &segPtr->u.c.center, segPtr->u.c.center,
			           segPtr->u.c.a0+segPtr->u.c.a1, segPtr->u.c.radius-drawData.radius );
		} else {
			Translate( &segPtr->u.c.center, segPtr->u.c.center,
			           (segPtr->u.c.a0+segPtr->u.c.a1)/2.0, segPtr->u.c.radius-drawData.radius );
		}
		DrawDescSetMode(CE, DESC_CHANGE);
		segPtr->u.c.radius = drawData.radius;
		drawData.length = 2*M_PI*segPtr->u.c.radius*(segPtr->type==SEG_CRVLIN
		                  ?segPtr->u.c.a1/360:1.0);
		DrawDescSetMode(LN, DESC_CHANGE|DESC_RO );
		break;
	case A1:  //Angle of first point of curve
		segPtr->u.c.a0 = NormalizeAngle(drawData.angle0);
		drawData.angle1 = NormalizeAngle(segPtr->u.c.a0+segPtr->u.c.a1);
		DrawDescSetMode(A2, DESC_CHANGE);
		break;
	case A2:
		segPtr->u.c.a0 = NormalizeAngle( drawData.angle1-segPtr->u.c.a1);
		drawData.angle0 = NormalizeAngle( segPtr->u.c.a0 );
		DrawDescSetMode(A1, DESC_CHANGE);
		break;
	case BE:
		BenchUpdateOrientationList( VP2L( wListGetItemContext(DrawDescGetControl(BE),
		                                  drawData.benchChoice)),
		                            DrawDescGetControl(OR) );
		if ( drawData.benchOrient < wListGetCount(DrawDescGetControl(OR) ) ) {
			wListSetIndex(DrawDescGetControl(OR), drawData.benchOrient );
		} else {
			drawData.benchOrient = 0;
		}
		segPtr->u.l.option = GetBenchData( VP2L(wListGetItemContext(
		                DrawDescGetControl(BE), drawData.benchChoice)), drawData.benchOrient );
		break;
	case OR:
		segPtr->u.l.option = GetBenchData( VP2L(wListGetItemContext(
		                DrawDescGetControl(BE), drawData.benchChoice)), drawData.benchOrient );
		break;
	case DS:
		segPtr->u.l.option = drawData.dimenSize;
		break;
	case TP:;
		UNREORIGIN(segPtr->u.t.pos, drawData.endPt[0], 0.0, xx->orig );
		break;
	case PP:
		off.x = drawData.endPt[0].x - drawData.oldE0.x;
		off.y = drawData.endPt[0].y - drawData.oldE0.y;
		for (int i=0; i<segPtr->u.p.cnt; i++) {
			REORIGIN( pt, segPtr->u.p.pts[i].pt, 0.0, xx->orig );
			pt.x += off.x;
			pt.y += off.y;
			if (i<4) {
				drawData.endPt[i] = pt;
			}
			UNREORIGIN( segPtr->u.p.pts[i].pt, pt, 0.0, xx->orig );
		}
		break;
	case TA:
		segPtr->u.t.angle = NormalizeAngle( drawData.angle );
		break;
	case TS:
		fontSize = (long)segPtr->u.t.fontSize;
		UpdateFontSizeList( &fontSize, DrawDescGetControl(TS), drawData.fontSizeInx );
		segPtr->u.t.fontSize = fontSize;
		break;
	case FL:
		if (segPtr->type == SEG_TEXT) {
			segPtr->u.t.filled = drawData.filled;
			break;
		}
		if (segPtr->type == SEG_POLY && drawData.open) {
			segPtr->u.p.polyType = POLYLINE;
			drawData.filled = FALSE;
			DrawDescSetMode(FL, DESC_CHANGE|DESC_RO);
			break;
		}
		if(drawData.filled) {
			if (segPtr->type == SEG_POLY) {
				segPtr->type = SEG_FILPOLY;
				drawData.open = FALSE;
				DrawDescSetMode(OP, DESC_CHANGE|DESC_RO);
			}
			if (segPtr->type == SEG_CRVLIN) {
				segPtr->type = SEG_FILCRCL;
				drawData.length = 0.0;
				DrawDescSetMode(LN, DESC_CHANGE|DESC_RO);
			}
		} else {
			if (segPtr->type == SEG_FILPOLY) {
				segPtr->type = SEG_POLY;
				drawData.open = FALSE;
				DrawDescSetMode(OP, DESC_CHANGE);
			}
			if (segPtr->type == SEG_FILCRCL) {
				segPtr->type = SEG_CRVLIN;
				segPtr->u.c.a0 = 0.0;
				segPtr->u.c.a1 = 360.0;
				drawData.length = 2*M_PI*segPtr->u.c.radius;
				DrawDescSetMode(LN, DESC_CHANGE|DESC_RO);
			}
		}
		break;
	case OP:
		if (drawData.filled || (segPtr->type != SEG_POLY)) {
			drawData.open = FALSE;
			DrawDescSetMode(OP, DESC_CHANGE);
			break;
		}
		if (drawData.open) {
			if (segPtr->type == SEG_POLY && segPtr->u.p.polyType == FREEFORM) {
				segPtr->u.p.polyType = POLYLINE;
				drawData.filled = FALSE;
				DrawDescSetMode(FL, DESC_CHANGE|DESC_RO);
			}
		} else {
			if (segPtr->type == SEG_POLY && segPtr->u.p.polyType == POLYLINE) {
				segPtr->u.p.polyType = FREEFORM;
				drawData.filled = FALSE;
				DrawDescSetMode(FL, DESC_CHANGE);
			}
		}
		break;
	case BX:
		segPtr->u.t.boxed = drawData.boxed;
		break;
	case TX:
		if ( wTextGetModified(DrawDescGetControl(TX) ) ||   inPlayback ) {
			int len = wTextGetSize(DrawDescGetControl(TX));
			if ( !descUndoStarted ) {
				UndoStart( _("Change Track"), "Change Text");
				descUndoStarted = TRUE;
			}
			UndoModify( trk );
			// The Undo snapshot has its own copy (StoreDraw(); Development
			// Issues #122)
			MyFree( segPtr->u.t.string );
			if (len>STR_HUGE_SIZE-8) {                   //Truncate string to max
				len = STR_HUGE_SIZE-8;
				ErrorMessage( MSG_TEXT_TOO_LONG );
			}
			segPtr->u.t.string = (char *)MyMalloc(len+1);
			wTextGetText(DrawDescGetControl(TX), segPtr->u.t.string, len+1);
			segPtr->u.t.string[len] = '\0';				//Make sure of null term
		}

		break;
	case LY:
		SetTrkLayer( trk, drawData.layer);
		break;
	case LK:
		drawData.rotate_angle = 0.0;
		DrawDescSetMode(RA, DESC_CHANGE|DESC_RO);
		break;
	case LT:
		xx->lineType = drawData.lineType;
		break;
	default:
		CHECKMSG( FALSE,  ( "bad op: %d", inx ) );
	}
	drawData.oldE0 = drawData.endPt[0];
	drawData.oldE1 = drawData.endPt[1];
	drawData.oldAngle = drawData.rotate_angle;
	drawData.oldOrigin = drawData.origin;
	ComputeDrawBoundingBox( trk );
	DrawNewTrack( trk );
	TempRedraw(); // UpdateDraw
}


static void DescribeDraw( track_p trk, char * str, CSIZE_T len )
{
	struct extraDataDraw_t *xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	coOrd pos = oldMarker;
	trkSeg_p segPtr;
	char * title = NULL;

	curDescData = NULL;
	curDescMap = NULL;
	curDescCnt = 0;

	DistanceSegs( xx->orig, xx->angle, xx->segCnt, xx->segs, &pos, &drawSegInx );
	if ( drawSegInx==-1 ) {
		return;
	}
	segPtr = &xx->segs[drawSegInx];
	LOG( log_describedraw, 1, ("DescribeDraw Seg:%d\n", segPtr->type ) );
	// Properties edits a drawn object without a rotation, so the cases below
	// store its rotation in the segment and set the angle to 0. That has to
	// happen to every segment, and to a curve's start angle as well: an object
	// with more than one segment, or a rotated curved line, otherwise moved
	// as soon as its Properties were opened. With the angle 0, the per-type
	// code below changes nothing more.
	if ( xx->angle != 0.0 ) {
		RotateSegs( xx->segCnt, xx->segs, zero, xx->angle );
		xx->angle = 0.0;
	}
	drawData.color = segPtr->color;
	drawData.bg_color = segPtr->bg_color;
	drawData.layer = GetTrkLayer(trk);
	drawData.lineWidth = segPtr->lineWidth;
	drawData.pivot = DESC_PIVOT_MID;

	if ((xx->orig.x == 0.0) && (xx->orig.y == 0.0)) { drawData.lock_origin = FALSE; }
	else { drawData.lock_origin = TRUE; }

	drawData.rotate_angle = 0.0;

	switch ( segPtr->type ) {
	case SEG_STRLIN:
	case SEG_DIMLIN:
	case SEG_BENCH:
	case SEG_TBLEDGE:
		REORIGIN( drawData.endPt[0], segPtr->u.l.pos[0], xx->angle, xx->orig );
		REORIGIN( drawData.endPt[1], segPtr->u.l.pos[1], xx->angle, xx->orig );
		drawData.length = FindDistance( drawData.endPt[0], drawData.endPt[1] );
		drawData.angle = FindAngle( drawData.endPt[0], drawData.endPt[1] );
		drawData.origin = xx->orig;
		//Remove input Angle (if any)
		UNREORIGIN(segPtr->u.l.pos[0], drawData.endPt[0], 0.0, xx->orig);
		UNREORIGIN(segPtr->u.l.pos[1], drawData.endPt[1], 0.0, xx->orig);
		xx->angle = 0.0;
		switch (segPtr->type) {
		case SEG_STRLIN:
			title = N_("Straight Line");
			drawData.lineType = (wIndex_t)xx->lineType;
			static descData_t straightDescData[] = { xE0, xE1, xLA, xLN, xPV, xLW, xLT, xCO, xLK, xOI, xRA, xLY, xEND };
			static drawDesc_e straightDescMap[] = { E0, E1, LA, LN, PV, LW, LT, CO, LK, OI, RA, LY, END };
			curDescData = straightDescData;
			curDescMap = straightDescMap;
			curDescCnt = COUNT( straightDescData );
			if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
			break;
		case SEG_DIMLIN:
			title = N_("Dimension Line");
			drawData.dimenSize = (wIndex_t)segPtr->u.l.option;
			static descData_t dimLineData[] = { xE0, xE1, xLA, xLN, xPV, xDS, xLY, xEND };
			static drawDesc_e dimLineMap[] = { E0, E1, LA, LN, PV, DS, LY, END };
			curDescData = dimLineData;
			curDescMap = dimLineMap;
			curDescCnt = COUNT( dimLineData );
			break;
		case SEG_BENCH:
			title = N_("Lumber");
			drawData.benchChoice = GetBenchListIndex( segPtr->u.l.option );
			drawData.benchOrient = (wIndex_t)(segPtr->u.l.option&0xFF);
			static descData_t benchData[] = { xE0, xE1, xLA, xLN, xPV, xCO, xBE, xOR, xLY, xEND };
			static drawDesc_e benchMap[] = { E0, E1, LA, LN, PV, CO, BE, OR, LY, END };
			curDescData = benchData;
			curDescMap = benchMap;
			curDescCnt = COUNT( benchData );
			break;
		case SEG_TBLEDGE:
			title = N_("Table Edge");
			static descData_t tblEdgeData[] = { xE0, xE1, xLA, xLN, xPV, xLY, xEND };
			static drawDesc_e tblEdgeMap[] = { E0, E1, LA, LN, PV, LY, END };
			curDescData = tblEdgeData;
			curDescMap = tblEdgeMap;
			curDescCnt = COUNT( tblEdgeData );
			break;
		default:
			LOG( log_describedraw, 1, ( "unexpected segPtr->type %d in DescribeDraw\n",
			                            segPtr->type ) )
			break;
		}
		break;
	case SEG_CRVLIN:
		REORIGIN( drawData.center, segPtr->u.c.center, xx->angle, xx->orig );
		//Remove input Angle (if any)
		UNREORIGIN(segPtr->u.c.center, drawData.center, 0.0, xx->orig);
		xx->angle = 0.0;
		drawData.radius = fabs(segPtr->u.c.radius);
		drawData.origin = xx->orig;
		// This sets CHANGE
		drawData.lineType = (wIndex_t)xx->lineType;
		if ( segPtr->u.c.a1 >= 360.0 ) {
			title = N_("Circle");
			drawData.filled = FALSE;
			drawData.length = 2*M_PI*segPtr->u.c.radius;
			static descData_t circleData[] = { xCE, xRD, xLN, xLW, xLT, xCO, xFL, xLK, xOI, xRA, xLY, xEND };
			static drawDesc_e circleMap[] = { CE, RD, LN, LW, LT, CO, FL, LK, OI, RA, LY, END };
			curDescData = circleData;
			curDescMap = circleMap;
			curDescCnt = COUNT( circleData );
		} else {
			drawData.angle = segPtr->u.c.a1;
			drawData.angle0 = NormalizeAngle( segPtr->u.c.a0+xx->angle );
			drawData.angle1 = NormalizeAngle( drawData.angle0+drawData.angle );
			drawData.length = 2*M_PI*segPtr->u.c.radius*segPtr->u.c.a1/360;
			title = N_("Curved Line");
			static descData_t curveData[] = { xCE, xAL, xA1, xA2, xRD, xLN, xPV, xLW, xLT, xCO, xLK, xOI, xRA, xLY, xEND };
			static drawDesc_e curveMap[] = { CE, AL, A1, A2, RD, LN, PV, LW, LT, CO, LK, OI, RA, LY, END };
			curDescData = curveData;
			curDescMap = curveMap;
			curDescCnt = COUNT( curveData );
		}
		if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
		break;
	case SEG_FILCRCL:
		REORIGIN( drawData.center, segPtr->u.c.center, xx->angle, xx->orig );
		//Remove input Angle (if any)
		UNREORIGIN(segPtr->u.c.center, drawData.center, 0.0, xx->orig);
		xx->angle = 0.0;
		drawData.radius = fabs(segPtr->u.c.radius);
		drawData.origin = xx->orig;
		drawData.filled = TRUE;
		drawData.length = 0.0;
		title = N_("Filled Circle");
		static descData_t filledCircleData[] = { xCE, xRD, xLN, xCO, xPV, xFL, xLK, xOI, xRA, xEND };
		static drawDesc_e filledCircleMap[] = { CE, RD, LN, CO, PV, FL, LK, OI, RA, END };
		curDescData = filledCircleData;
		curDescMap = filledCircleMap;
		curDescCnt = COUNT( filledCircleData );
		if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
		DrawDescSetMode( LN, DESC_CHANGE|DESC_RO );
		break;
	case SEG_POLY:
	case SEG_FILPOLY:;
		BOOL_T filled = FALSE;
		if (segPtr->type == SEG_FILPOLY) { filled = TRUE; }
		REORIGIN(drawData.endPt[0],segPtr->u.p.pts[0].pt, xx->angle, xx->orig);
		//Remove input Angle (if any)
		for (int i=0; i<segPtr->u.p.cnt; i++) {
			coOrd pt;
			REORIGIN(pt,segPtr->u.p.pts[i].pt, xx->angle, xx->orig);
			UNREORIGIN(segPtr->u.p.pts[i].pt, pt, 0.0, xx->orig);
		}
		xx->angle = 0.0;
		drawData.pointCount = segPtr->u.p.cnt;
		drawData.filled = filled;
		drawData.angle = 0.0;
		drawData.origin = xx->orig;
		drawData.open= FALSE;
//mode		drawDesc[OP].mode = filled?DESC_RO:0;
		switch (segPtr->u.p.polyType) {
		case RECTANGLE:
			title = filled?N_("Filled Rectangle"):N_("Rectangle");
			drawData.width = FindDistance(segPtr->u.p.pts[0].pt, segPtr->u.p.pts[1].pt);
			drawData.height = FindDistance(segPtr->u.p.pts[0].pt, segPtr->u.p.pts[3].pt);
			for(int i=0; i<4; i++) {
				REORIGIN( drawData.endPt[i], segPtr->u.p.pts[i].pt, xx->angle, xx->orig );
			}
			drawData.origin = xx->orig;
			static descData_t rectangleData[] = { xPP, xHT, xWT, xLW, xLT, xCO, xFL, xOP, xLK, xRA, xLY, xEND };
			static drawDesc_e rectangleMap[] = { PP, HT, WT, LW, LT, CO, FL, OP, LK, RA, LY, END };
			curDescData = rectangleData;
			curDescMap = rectangleMap;
			curDescCnt = COUNT( rectangleData );
			if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
			break;
		case POLYLINE:
			title = N_("Polyline");
			drawData.open=TRUE;
			drawData.filled= FALSE;
//DESC_RO			drawDesc[FL].mode = DESC_RO;
			static descData_t polylineData[] = { xPP, xVC, xLW, xLT, xCO, xFL, xOP, xLK, xOI, xRA, xLY, xEND };
			static drawDesc_e polylineMap[] = { PP, VC, LW, LT, CO, FL, OP, LK, OI, RA, LY, END };
			curDescData = polylineData;
			curDescMap = polylineMap;
			curDescCnt = COUNT( polylineData );
			if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
			break;
		default:
			title = filled?N_("Filled Polygon"):N_("Polygon");
			static descData_t polygonData[] = { xPP, xVC, xLW, xLT, xCO, xFL, xOP, xLK, xOI, xRA, xLY, xEND };
			static drawDesc_e polygonMap[] = { PP, VC, LW, LT, CO, FL, OP, LK, OI, RA, LY, END };
			curDescData = polygonData;
			curDescMap = polygonMap;
			curDescCnt = COUNT( polygonData );
			if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
		}
		break;
	case SEG_TEXT:
		REORIGIN( drawData.endPt[0], segPtr->u.t.pos, xx->angle, xx->orig );
		UNREORIGIN( segPtr->u.t.pos, drawData.endPt[0], 0.0, xx->orig );
		// Unlike lines/curves/polygons, text has its own angle independent of
		// position (DrawSegsO renders it at xx->angle + u.t.angle); fold the
		// compound's angle in before it's discarded below, or the text's
		// contribution from the compound's rotation is silently lost (SF #559).
		segPtr->u.t.angle = NormalizeAngle( segPtr->u.t.angle + xx->angle );
		xx->angle = 0.0;
		drawData.angle = segPtr->u.t.angle;  //Text Angle
		drawData.origin = xx->orig;
		strncpy( drawData.text, segPtr->u.t.string, sizeof drawData.text );
		drawData.text[sizeof drawData.text-1] ='\0';
		drawData.boxed = segPtr->u.t.boxed;
		drawData.filled = segPtr->u.t.filled;
		title = N_("Text");
		static descData_t textData[] = { xTP, xTS, xTX, xTA, xCO, xBG, xLK, xOI, xBX, xFL, xEND };
		static drawDesc_e textMap[] = { TP, TS, TX, TA, CO, BG, LK, OI, BX, FL, END };
		curDescData = textData;
		curDescMap = textMap;
		curDescCnt = COUNT( textData );
		if (!drawData.lock_origin) { DrawDescSetMode(RA, DESC_RO); }
		break;
	default:
		CHECK(FALSE);
		;
	}

	// Handle special cases
	for ( int inx = 0; inx < curDescCnt; inx++ ) {
		int mode = 0;
		switch( curDescMap[inx] ) {
		case LY:
			mode |= DESC_NOREDRAW;
			break;
		case RA:
			if (!drawData.lock_origin) { mode |= DESC_RO; }
			break;
		case OP:
			if ( segPtr->type == SEG_FILPOLY || segPtr->type == SEG_POLY ) {
				if ( drawData.filled ) {
					mode |= DESC_RO;
				}
			}
			break;
		case FL:
			if ( segPtr->type == SEG_FILPOLY || segPtr->type == SEG_POLY ) {
				if (segPtr->u.p.polyType == POLYLINE ) {
					if ( drawData.filled ) {
						mode |= DESC_RO;
					}
				}
			}
			break;
		default:
			break;
		}
		curDescData[inx].mode |= mode;
	}

	snprintf( str, len, _("%s(%d) Layer=%u"), _(title), GetTrkIndex(trk),
	          GetTrkLayer(trk)+1 );

	if (!inDescribeCmd) { return; }

	drawData.oldE0 = drawData.endPt[0];
	drawData.oldE1 = drawData.endPt[1];
	drawData.oldAngle = drawData.rotate_angle;
	drawData.oldOrigin = drawData.origin;

	// DoDescribe's FormLoadControls applies drawData.fontSizeInx to the font
	// size list as the previous text left it, and LoadFontSizeList below fires
	// a real "changed" too: both commit through UpdateDraw(TS) and can clobber
	// u.t.fontSize (e.g. to 4, the list's first entry). Keep the list's current
	// index so the load is a no-op, and snapshot the size to restore it after
	// the reload (cf. the BE snapshot below, GTK3 issue #22).
	FONTSIZE_T textFontSize = 0;
	if ( segPtr->type==SEG_TEXT ) {
		textFontSize = segPtr->u.t.fontSize;
		if ( DrawDescGetControl(TS) != NULL ) {
			drawData.fontSizeInx = wListGetIndex( DrawDescGetControl(TS) );
		}
	}

	DoDescribe( title, trk, curDescData, UpdateDraw );
	if ( segPtr->type==SEG_BENCH && DrawDescGetControl(BE)!=NULL
	     && DrawDescGetControl(OR)!=NULL) {
		// BenchLoadLists() clears and repopulates the BE list, ending with its
		// own internal wListSetIndex(choiceL, 0). That fires a real GTK
		// "changed" signal, which reaches case BE: below *before* this
		// function gets to restore the correct selection -- clobbering
		// drawData.benchChoice/benchOrient (and, via that, segPtr->u.l.option)
		// to whatever sits at list index 0. Snapshot into locals first and
		// restore/recompute from them, not from the (possibly-clobbered)
		// drawData fields directly (GTK3 issue #22).
		wIndex_t savedBenchChoice = drawData.benchChoice;
		wIndex_t savedBenchOrient = drawData.benchOrient;
		BenchLoadLists( DrawDescGetControl(BE),
		                DrawDescGetControl(OR) );
		drawData.benchChoice = savedBenchChoice;
		drawData.benchOrient = savedBenchOrient;
		wListSetIndex( DrawDescGetControl(BE), drawData.benchChoice );
		BenchUpdateOrientationList( VP2L(wListGetItemContext(
		                DrawDescGetControl(BE), drawData.benchChoice)),DrawDescGetControl(OR));
		wListSetIndex( DrawDescGetControl(OR), drawData.benchOrient );
		segPtr->u.l.option = GetBenchData( VP2L(wListGetItemContext(
		                DrawDescGetControl(BE), drawData.benchChoice)), drawData.benchOrient );
	}
	if ( (segPtr->type==SEG_STRLIN || segPtr->type==SEG_CRVLIN
	      || segPtr->type==SEG_POLY) && DrawDescGetControl(LT)!=NULL) {
		wListClear( DrawDescGetControl(LT) );
		wComboBoxAddValue(DrawDescGetControl(LT), _("Solid"), I2VP(0 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("Dash"), I2VP(1 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("Dot"), I2VP(2 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("DashDot"), I2VP(3 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("DashDotDot"), I2VP(4 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("CenterDot"), I2VP(5 ));
		wComboBoxAddValue(DrawDescGetControl(LT), _("PhantomDot"), I2VP(6 ));
		wListSetIndex(DrawDescGetControl(LT), drawData.lineType );
	}
	if ( segPtr->type==SEG_DIMLIN && DrawDescGetControl(DS)!=NULL ) {
		wListClear( DrawDescGetControl(DS) );
		wComboBoxAddValue(DrawDescGetControl(DS), _("Tiny"), I2VP(0 ));
		wComboBoxAddValue(DrawDescGetControl(DS), _("Small"), I2VP(1 ));
		wComboBoxAddValue(DrawDescGetControl(DS), _("Medium"), I2VP(2 ));
		wComboBoxAddValue(DrawDescGetControl(DS), _("Large"), I2VP(3 ));
		wListSetIndex(DrawDescGetControl(DS), drawData.dimenSize );
	}
	if ( segPtr->type==SEG_TEXT && DrawDescGetControl(TS)!=NULL ) {
		LoadFontSizeList(DrawDescGetControl(TS), (long)textFontSize );
		drawData.fontSizeInx = wListGetIndex( DrawDescGetControl(TS) );
		if ( segPtr->u.t.fontSize != textFontSize ) {
			UndrawNewTrack( trk );
			segPtr->u.t.fontSize = textFontSize;
			ComputeDrawBoundingBox( trk );
			DrawNewTrack( trk );
		}
	}
}


static void DrawDraw( track_p t, drawCmd_p d, wDrawColor color )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(t, T_DRAW, extraDataDraw_t);
	unsigned long NotSolid = ~(DC_NOTSOLIDLINE);
	d->options &= NotSolid;
	if (xx->lineType == DRAWLINESOLID) {}
	else if (xx->lineType == DRAWLINEDASH) { d->options |= DC_DASH; }
	else if (xx->lineType == DRAWLINEDOT) { d->options |= DC_DOT; }
	else if (xx->lineType == DRAWLINEDASHDOT) { d->options |= DC_DASHDOT; }
	else if (xx->lineType == DRAWLINEDASHDOTDOT) { d->options |= DC_DASHDOTDOT; }
	else if (xx->lineType == DRAWLINECENTER) { d->options |= DC_CENTER; }
	else if (xx->lineType == DRAWLINEPHANTOM) { d->options |= DC_PHANTOM; }
	DrawSegs( d, xx->orig, xx->angle, xx->segs, xx->segCnt, 0.0, color );
	d->options = d->options&~(DC_NOTSOLIDLINE);
}


static void DeleteDraw( track_p t )
{
	/* Get rid of the points, text and arcs of every segment */
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(t, T_DRAW, extraDataDraw_t);
	FreeFilledDraw( xx->segCnt, xx->segs );
}


static BOOL_T WriteDraw( track_p t, FILE * f )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(t, T_DRAW, extraDataDraw_t);
	BOOL_T rc = TRUE;
	rc &= fprintf(f, "DRAW %d %u %d 0 0 %0.6f %0.6f 0 %0.6f\n", GetTrkIndex(t),
	              GetTrkLayer(t),
	              xx->lineType,
	              xx->orig.x, xx->orig.y, xx->angle )>0;
	rc &= WriteSegs( f, xx->segCnt, xx->segs );
	return rc;
}


static BOOL_T ReadDraw( char * header )
{
	track_p trk;
	wIndex_t index;
	coOrd orig;
	DIST_T elev;
	ANGLE_T angle;
	wIndex_t layer;
	int lineType;
	struct extraDataDraw_t * xx;

	if ( !GetArgs( header+5,
	               paramVersion<3?"dXXpYf":paramVersion<9?"dLX00pYf":"dLd00pff",
	               &index, &layer, &lineType, &orig, &elev, &angle ) ) {
		return FALSE;
	}
	if ( !ReadSegs() ) {
		return FALSE;
	}
	if (tempSegs_da.cnt == 1) {
		trk = MakeDrawFromSeg1( index, orig, angle, &tempSegs(0) );
		// The track has its own copy of the points and text ReadSegs() read
		FreeFilledDraw( tempSegs_da.cnt, &tempSegs(0) );
		xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
		xx->lineType = lineType;
		SetTrkLayer( trk, layer );
	} else {
		trk = NewTrack( index, T_DRAW, 0,
		                sizeof *xx + (tempSegs_da.cnt-1) * sizeof *(trkSeg_p)0 );
		SetTrkLayer( trk, layer );
		xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
		xx->orig = orig;
		xx->angle = angle;
		xx->segCnt = tempSegs_da.cnt;
		xx->lineType = lineType;
		memcpy( xx->segs, &tempSegs(0), tempSegs_da.cnt * sizeof *(trkSeg_p)0 );
		// The points and text ReadSegs() read are the track's now
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		FixUpBezierSegs( xx->segs, xx->segCnt );
		ComputeDrawBoundingBox( trk );
	}
	return TRUE;
}


static void MoveDraw( track_p trk, coOrd off )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);

	trkSeg_p segPtr = &xx->segs[0];

	if (xx->orig.x == 0.0 && xx->orig.y == 0.0) {   //No origin set
		switch(segPtr->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			for (int i=0; i<segPtr->u.p.cnt; i++) {
				REORIGIN( segPtr->u.p.pts[i].pt, segPtr->u.p.pts[i].pt, 0.0, off );
			}
			break;
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			for (int i=0; i<2; i++) {
				REORIGIN( segPtr->u.l.pos[i], segPtr->u.l.pos[i], 0.0, off );
			}
			break;
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			REORIGIN( segPtr->u.c.center, segPtr->u.c.center, 0.0, off );
			break;
		case SEG_TEXT:
			REORIGIN( segPtr->u.t.pos, segPtr->u.t.pos, 0.0, off );
			break;
		default:;
		}

	} else {
		xx->orig.x += off.x;
		xx->orig.y += off.y;
	}
	ComputeDrawBoundingBox( trk );
}


static void RotateDraw( track_p trk, coOrd orig, ANGLE_T angle )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	trkSeg_p segPtr = &xx->segs[0];
	if (xx->orig.x == 0.0 && xx->orig.y == 0.0) {   //No origin set
		switch(segPtr->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			for (int i=0; i<segPtr->u.p.cnt; i++) {
				Rotate(&segPtr->u.p.pts[i].pt, orig, angle );
			}
			break;
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			for (int i=0; i<2; i++) {
				Rotate( &segPtr->u.l.pos[i], orig, angle );
			}
			break;
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			Rotate( &segPtr->u.c.center, orig, angle );
			segPtr->u.c.a0 = NormalizeAngle(segPtr->u.c.a0 + angle);
			break;
		case SEG_TEXT:
			Rotate( &segPtr->u.t.pos, orig, angle );
			segPtr->u.t.angle = NormalizeAngle(segPtr->u.t.angle+angle+xx->angle);
			break;
		default:;
		}
	} else {
		Rotate( &xx->orig, orig, angle );
		xx->angle = NormalizeAngle( xx->angle + angle );
	}
	ComputeDrawBoundingBox( trk );
}


static void RescaleDraw( track_p trk, FLOAT_T ratio )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	xx->orig.x *= ratio;
	xx->orig.y *= ratio;
	RescaleSegs( xx->segCnt, xx->segs, ratio, ratio, ratio );
}

static drawModContext_t drawModCmdContext = {
	InfoMessage,
	DoRedraw,
	&mainD
};


static BOOL_T infoSubst = FALSE;

static paramFloatRange_t r100_100 = { -100.0, 100.0, 50 };  //Allow negative numbers
static paramFloatRange_t r0_10000 = { 0, 10000 };
static paramFloatRange_t r360_360 = { -360, 360, 80 };
static paramFloatRange_t r0_360 = { 0, 360, 80 };

static paramData_t drawModPolyPLs[] = {
	{ PD_FLOAT, &drawModCmdContext.length, "dmp-length", PDO_NOPREF|PDO_DIM|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Seg Lth") },
	{ PD_FLOAT, &drawModCmdContext.abs_angle, "dmp-angle", PDO_NOPREF|PDO_NORECORD|BO_ENTER, &r360_360, N_("Reg Ang") }
};
static paramGroup_t drawModPolyPG =
{ "drawModPoly", PGO_FULLDIALOGFROMBUILDER, drawModPolyPLs, COUNT( drawModPolyPLs ) };

static paramData_t drawModRectPLs[] = {
	{ PD_FLOAT, &drawModCmdContext.width, "dmr-width", PDO_NOPREF|PDO_DIM|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Width") },
	{ PD_FLOAT, &drawModCmdContext.height, "dmr-height", PDO_NOPREF|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Height") }
};
static paramGroup_t drawModRectPG =
{ "drawModRect", PGO_FULLDIALOGFROMBUILDER, drawModRectPLs, COUNT( drawModRectPLs ) };

static paramData_t drawModStraightPLs[] = {
	{ PD_FLOAT, &drawModCmdContext.length, "dms-length", PDO_NOPREF|PDO_DIM|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Length") },
	{ PD_FLOAT, &drawModCmdContext.angle, "dms-angle", PDO_NOPREF|PDO_NORECORD|BO_ENTER, &r360_360, N_("Angle") }
};
static paramGroup_t drawModStraightPG =
{ "drawModStraight", PGO_FULLDIALOGFROMBUILDER, drawModStraightPLs, COUNT( drawModStraightPLs ) };

static paramData_t drawModCurvePLs[] = {
	{ PD_FLOAT, &drawModCmdContext.radius, "dmu-radius", PDO_NOPREF|PDO_DIM|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Radius") },
	{ PD_FLOAT, &drawModCmdContext.angle, "dmu-angle", PDO_NOPREF|PDO_NORECORD|BO_ENTER, &r0_360, N_("Angle") }
};
static paramGroup_t drawModCurvePG =
{ "drawModCurve", PGO_FULLDIALOGFROMBUILDER, drawModCurvePLs, COUNT( drawModCurvePLs ) };

static paramData_t drawModCirclePLs[] = {
	{ PD_FLOAT, &drawModCmdContext.radius, "dmi-radius", PDO_NOPREF|PDO_DIM|PDO_NORECORD|BO_ENTER, &r0_10000, N_("Radius") }
};
static paramGroup_t drawModCirclePG =
{ "drawModCircle", PGO_FULLDIALOGFROMBUILDER, drawModCirclePLs, COUNT( drawModCirclePLs ) };



static STATUS_T ModifyDraw( track_p trk, wAction_t action, coOrd pos )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	STATUS_T rc = C_CONTINUE;

	drawModCmdContext.trk = trk;
	drawModCmdContext.orig = xx->orig;
	drawModCmdContext.angle = xx->angle;
	drawModCmdContext.segCnt = xx->segCnt;
	drawModCmdContext.segPtr = xx->segs;
	drawModCmdContext.selected = GetTrkSelected(trk);

	paramGroup_p curDrawModPGp = NULL;

	switch(action&0xFF) {     //Remove Text value
	case C_START:
		drawModCmdContext.type = xx->segs[0].type;
		switch(drawModCmdContext.type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			drawModCmdContext.filled = (drawModCmdContext.type==SEG_FILPOLY)?TRUE:FALSE;
			drawModCmdContext.subtype = xx->segs[0].u.p.polyType;
			drawModCmdContext.open = (drawModCmdContext.subtype==POLYLINE)?TRUE:FALSE;
			break;
		case SEG_TEXT:
			InfoMessage("Text can only be modified with Property command");
			wBeep();
			return C_ERROR;
		default:
			break;

		}
		drawModCmdContext.rot_moved = FALSE;
		drawModCmdContext.rotate_state = FALSE;

		infoSubst = FALSE;
		rc = DrawGeomModify( C_START, pos, &drawModCmdContext );
		break;
	case C_DOWN:
		rc = DrawGeomModify( C_DOWN, pos, &drawModCmdContext );
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;
	case C_LDOUBLE:
		rc = DrawGeomModify( C_LDOUBLE, pos, &drawModCmdContext );
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;
	case wActionMove:
	case C_REDRAW:
		rc = DrawGeomModify( action, pos, &drawModCmdContext );
		break;
	case C_MOVE:
		ignoredDraw = trk;
		rc = DrawGeomModify( action, pos, &drawModCmdContext );
		ignoredDraw = NULL;
		break;
	case C_UP:
		ignoredDraw = trk;
		rc = DrawGeomModify( action, pos, &drawModCmdContext );
		ignoredDraw = NULL;
		curDrawModPGp = NULL;
		ComputeDrawBoundingBox( trk );
		if (drawModCmdContext.state == MOD_AFTER_PT) {
			switch(drawModCmdContext.type) {
			case SEG_POLY:
			case SEG_FILPOLY:
				if (xx->segs[0].u.p.polyType != RECTANGLE) {
					if (drawModCmdContext.prev_inx >= 0) {
						curDrawModPGp = &drawModPolyPG;
					}
				} else  {
					curDrawModPGp = &drawModRectPG;
				}
				break;
			case SEG_STRLIN:
			case SEG_BENCH:
			case SEG_DIMLIN:
			case SEG_TBLEDGE:
				curDrawModPGp = &drawModStraightPG;
				break;
			case SEG_CRVLIN:
			case SEG_FILCRCL:
				if ((drawModCmdContext.type == SEG_CRVLIN) && xx->segs[0].u.c.a1>0.0
				    && xx->segs[0].u.c.a1 <360.0) {
					curDrawModPGp = &drawModCurvePG;
				} else {
					curDrawModPGp = &drawModCirclePG;
				}
				break;
			default:
				InfoDefaultControls();
				infoSubst = FALSE;
				break;
			}
			if ( curDrawModPGp ) {
				curDrawModPGp->paramPtr[0].option &= ~PDO_NORECORD;
				if ( curDrawModPGp->paramCnt > 1 ) {
					curDrawModPGp->paramPtr[1].option &= ~PDO_NORECORD;
				}
				if ( curDrawModPGp->paramPtr[0].control == NULL ) {
					FormRegister( curDrawModPGp );
					FormCreateControls( curDrawModPGp );
				}
				FormLoadControls( curDrawModPGp );
				infoSubst = TRUE;
				InfoSetControls( mainW, curDrawModPGp->nameStr );
			}
		} else {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;
	case C_CMDMENU:
		menuPos = pos;
		wMenuPopupShow( drawModDelMI );
		wMenuPushEnable( drawModPointsMode,drawModCmdContext.rotate_state);
		wMenuPushEnable( drawModriginMode,!drawModCmdContext.rotate_state);
		wMenuPushEnable( drawModRound, FALSE);
		wMenuPushEnable( drawModVertex, FALSE);
		wMenuPushEnable( drawModSmooth, FALSE);
		wMenuPushEnable( drawModDel, FALSE);
		wMenuPushEnable( drawModFill, FALSE);
		wMenuPushEnable( drawModEmpty, FALSE);
		wMenuPushEnable( drawModClose, FALSE);
		wMenuPushEnable( drawModOpen, FALSE);
		wMenuPushEnable( drawModSolid, TRUE);
		wMenuPushEnable( drawModDot, TRUE);
		wMenuPushEnable( drawModDash, TRUE);
		wMenuPushEnable( drawModDashDot, TRUE);
		wMenuPushEnable( drawModDashDotDot, TRUE);
		wMenuPushEnable( drawModCenterDot, TRUE);
		wMenuPushEnable( drawModPhantom, TRUE);
		if (!drawModCmdContext.rotate_state && (drawModCmdContext.type == SEG_POLY
		                                        || drawModCmdContext.type == SEG_FILPOLY)) {
			wMenuPushEnable( drawModFill, (!drawModCmdContext.open)
			                 && (!drawModCmdContext.filled));
			wMenuPushEnable( drawModEmpty, (!drawModCmdContext.open)
			                 && (drawModCmdContext.filled));
			if (drawModCmdContext.subtype != RECTANGLE) {
				wMenuPushEnable( drawModDel,drawModCmdContext.prev_inx>=0);
				if ((!drawModCmdContext.open && drawModCmdContext.prev_inx>=0) ||
				    ((drawModCmdContext.prev_inx>0)
				     && (drawModCmdContext.prev_inx<drawModCmdContext.max_inx))) {
					wMenuPushEnable( drawModRound,TRUE);
					wMenuPushEnable( drawModVertex, TRUE);
					wMenuPushEnable( drawModSmooth, TRUE);
					wMenuPushEnable( drawModClose, drawModCmdContext.open);
					wMenuPushEnable( drawModOpen, !drawModCmdContext.open);
				}
			}
		}
		wMenuPushEnable( drawModOrigin,drawModCmdContext.rotate_state);
		wMenuPushEnable( drawModLast,drawModCmdContext.rotate_state
		                 && (drawModCmdContext.prev_inx>=0));
		wMenuPushEnable( drawModCenter,drawModCmdContext.rotate_state);
		break;
	case wActionExtKey:
	case C_TEXT:
		ignoredDraw = trk ;
		rc = DrawGeomModify( action, pos, &drawModCmdContext  );
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		ignoredDraw = NULL;
		if (rc == C_CONTINUE) { break; }
		__attribute__((fallthrough));
	case C_FINISH:
		ignoredDraw = trk;
		rc = DrawGeomModify( C_FINISH, pos, &drawModCmdContext  );
		xx->angle = drawModCmdContext.angle;
		xx->orig = drawModCmdContext.orig;
		ignoredDraw = NULL;
		DrawNewTrack( trk );
		ComputeDrawBoundingBox( trk );
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;
	case C_CONFIRM:
	case C_OK:
		rc = DrawGeomModify( action, pos, &drawModCmdContext  );
		ComputeDrawBoundingBox( trk );
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;
	case C_CANCEL:
		rc = DrawGeomModify( action, pos, &drawModCmdContext  );
		drawModCmdContext.state = MOD_NONE;
		if ( infoSubst ) {
			InfoDefaultControls();
			infoSubst = FALSE;
		}
		break;

	default:

		break;
	}
	return rc;
}


static void UngroupDraw( track_p trk )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	int inx;
	if ( xx->segCnt <= 1 ) {
		return;
	}
	DeleteTrack( trk, FALSE );
	for ( inx=0; inx<xx->segCnt; inx++ ) {
		trk = MakeDrawFromSeg( xx->orig, xx->angle, &xx->segs[inx] );
		if ( trk ) {
			SetTrkBits( trk, TB_SELECTED );
			DrawNewTrack( trk );
		}
	}
}


static ANGLE_T GetAngleDraw(
        track_p trk,
        coOrd pos,
        EPINX_T * ep0,
        EPINX_T * ep1 )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	ANGLE_T angle;

	pos.x -= xx->orig.x;
	pos.y -= xx->orig.y;
	Rotate( &pos, zero, -xx->angle );
	angle = GetAngleSegs( xx->segCnt, xx->segs, &pos, NULL, NULL, NULL, NULL, NULL);
	if ( ep0 ) { *ep0 = -1; }
	if ( ep1 ) { *ep1 = -1; }
	return NormalizeAngle( angle + xx->angle );
}



static BOOL_T EnumerateDraw(
        track_p trk )
{
	struct extraDataDraw_t * xx;

	if ( trk ) {
		xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
		if ( xx->segCnt < 1 ) {
			return FALSE;
		}
		BOOL_T content = FALSE;
		for ( int inx=0; inx<xx->segCnt; inx++ ) {
			trkSeg_p segPtr = &xx->segs[inx];
			if ( segPtr->type == SEG_BENCH ) {
				CountBench( segPtr->u.l.option, FindDistance( segPtr->u.l.pos[0],
				                segPtr->u.l.pos[1] ) );
				content = TRUE;
			}
		}
		return content;
	} else {
		TotalBench();
	}
	return TRUE;
}


static void FlipDraw(
        track_p trk,
        coOrd orig,
        ANGLE_T angle )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);

	trkSeg_p segPtr = &xx->segs[0];
	BOOL_T reorigin = FALSE;
	if (xx->orig.x == 0.0 && xx->orig.y == 0.0) {
		reorigin = TRUE;
	}
	FlipPoint( &xx->orig, orig, angle );
	xx->angle = NormalizeAngle( 2*angle - xx->angle + 180.0 );
	FlipSegs( xx->segCnt, xx->segs, zero, angle );


	if (reorigin) {
		switch(segPtr->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			for (int i=0; i<segPtr->u.p.cnt; i++) {
				REORIGIN( segPtr->u.p.pts[i].pt, segPtr->u.p.pts[i].pt, xx->angle, xx->orig);
			}
			break;
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			for (int i=0; i<2; i++) {
				REORIGIN( segPtr->u.l.pos[i], segPtr->u.l.pos[i], xx->angle, xx->orig);
			}
			break;
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			REORIGIN( segPtr->u.c.center, segPtr->u.c.center, xx->angle, xx->orig);
			segPtr->u.c.a0 = NormalizeAngle(segPtr->u.c.a0 + xx->angle);
			break;
		case SEG_TEXT:
			REORIGIN( segPtr->u.t.pos, segPtr->u.t.pos, xx->angle, xx->orig );
			break;
		default:;
		}
		xx->orig.x = 0.0, xx->orig.y = 0.0, xx->angle = 0.0;
	}

	ComputeDrawBoundingBox( trk );
}

/**
 * Copy what a draw's extra data points to for an Undo snapshot: a polygon's
 * points or a text's string (Development Issues #110, #122). The snapshot
 * stream copies the bytes at once.
 *
 * \param trk IN the draw
 * \param data OUT the points or the string
 * \param len OUT their size
 * \return TRUE if there is something to copy
 */
static BOOL_T StoreDraw(
        track_p trk,
        void **data,
        long * len)
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	if (xx->segs[0].type == SEG_POLY ||
	    xx->segs[0].type == SEG_FILPOLY) {
		*data = xx->segs[0].u.p.pts;
		*len = xx->segs[0].u.p.cnt* sizeof (pts_t);
		return TRUE;
	}
	if ( xx->segs[0].type == SEG_TEXT && xx->segs[0].u.t.string ) {
		*data = xx->segs[0].u.t.string;
		*len = (long)strlen( xx->segs[0].u.t.string ) + 1;
		return TRUE;
	}
	return FALSE;
}

static BOOL_T ReplayDraw(
        track_p trk,
        void * data,
        long len)
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	if (xx->segs[0].type == SEG_POLY ||
	    xx->segs[0].type == SEG_FILPOLY) {
		xx->segs[0].u.p.pts = MyMalloc(len);
		memcpy(xx->segs[0].u.p.pts,data,len);
	} else if ( xx->segs[0].type == SEG_TEXT && len > 0 &&
	            ((char *)data)[len-1] == '\0' ) {
		xx->segs[0].u.t.string = memdup( data, len );
	} else {
		return FALSE;
	}
	// The snapshot's arcs may be freed since: RebuildDraw() makes new ones
	for ( int inx=0; inx<xx->segCnt; inx++ ) {
		if ( xx->segs[inx].type == SEG_BEZLIN ||
		     xx->segs[inx].type == SEG_BEZTRK ) {
			DYNARR_INIT( trkSeg_t, xx->segs[inx].bezSegs );
		}
	}
	return TRUE;
}

/**
 * Work out the arcs of a draw's Bezier segments again after Undo read a
 * snapshot, which has none (Development Issues #131). Only a draw of more
 * than one segment has them: a single Bezier line is a T_BZRLIN.
 *
 * \param trk IN OUT the draw
 * \return TRUE
 */
static BOOL_T RebuildDraw( track_p trk )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	FixUpBezierSegs( xx->segs, xx->segCnt );
	return TRUE;
}

/**
 * Free the points a polygon's extra data owns, or a text's string, and the
 * arcs of Bezier segments, before Undo gives it the snapshot's copy
 * (ReplayDraw(); Development Issues #110, #122, #131).
 *
 * \param extra IN a copy of the draw's extra data
 */
static void ReleaseDraw( void * extra )
{
	struct extraDataDraw_t * xx = extra;
	if ( xx->segs[0].type == SEG_POLY ||
	     xx->segs[0].type == SEG_FILPOLY ) {
		MyFree( xx->segs[0].u.p.pts );
	} else if ( xx->segs[0].type == SEG_TEXT ) {
		MyFree( xx->segs[0].u.t.string );
	}
	for ( int inx=0; inx<xx->segCnt; inx++ ) {
		if ( xx->segs[inx].type == SEG_BEZLIN ||
		     xx->segs[inx].type == SEG_BEZTRK ) {
			DYNARR_FREE( trkSeg_t, xx->segs[inx].bezSegs );
		}
	}
}

/**
 * Give a polygon back its points, or a text its string, and Bezier segments
 * their arcs, after Undo read a snapshot without a copy (a deleted object's)
 * over its extra data.
 *
 * \param extra IN OUT the extra data read from the snapshot
 * \param live IN a copy of the extra data the draw had before
 */
static void KeepDraw( void * extra, const void * live )
{
	struct extraDataDraw_t * xx = extra;
	const struct extraDataDraw_t * lx = live;
	if ( ( xx->segs[0].type == SEG_POLY ||
	       xx->segs[0].type == SEG_FILPOLY ) &&
	     xx->segs[0].type == lx->segs[0].type ) {
		xx->segs[0].u.p.pts = lx->segs[0].u.p.pts;
		xx->segs[0].u.p.cnt = lx->segs[0].u.p.cnt;
	} else if ( xx->segs[0].type == SEG_TEXT &&
	            lx->segs[0].type == SEG_TEXT ) {
		xx->segs[0].u.t.string = lx->segs[0].u.t.string;
	}
	for ( int inx=0; inx<xx->segCnt; inx++ ) {
		if ( xx->segs[inx].type == SEG_BEZLIN ||
		     xx->segs[inx].type == SEG_BEZTRK ) {
			xx->segs[inx].bezSegs = lx->segs[inx].bezSegs;
		}
	}
}

static BOOL_T QueryDraw( track_p trk, int query )
{
	const struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW,
	                                    extraDataDraw_t);
	switch(query) {
	case Q_IS_DRAW:
		return TRUE;
	case Q_IS_POLY:
		if ((xx->segs[0].type == SEG_POLY) || (xx->segs[0].type == SEG_FILPOLY) ) {
			return TRUE;
		} else {
			return FALSE;
		}
	case Q_IS_TEXT:
		if (xx->segs[0].type== SEG_TEXT) { return TRUE; }
		else { return FALSE; }
	case Q_GET_NODES:
		return TRUE;
	case Q_CAN_PARALLEL:
	case Q_MODIFY_CAN_SPLIT:
		if ((xx->segs[0].type == SEG_STRLIN) ||
		    (xx->segs[0].type == SEG_CRVLIN) ||
		    (xx->segs[0].type == SEG_BEZLIN) ||
		    (xx->segs[0].type == SEG_FILCRCL) ||
		    (xx->segs[0].type == SEG_FILPOLY) ||
		    (xx->segs[0].type == SEG_POLY) ||
		    (xx->segs[0].type == SEG_BENCH) ||
		    (xx->segs[0].type == SEG_TBLEDGE)
		   ) { return TRUE; }
		else { return FALSE; }
	default:
		return FALSE;
	}
}

static wBool_t CompareDraw( track_cp trk1, track_cp trk2 )
{
	struct extraDataDraw_t *xx1 = GET_EXTRA_DATA( trk1, T_DRAW, extraDataDraw_t );
	struct extraDataDraw_t *xx2 = GET_EXTRA_DATA( trk2, T_DRAW, extraDataDraw_t );
	char * cp = message + strlen(message);
	REGRESS_CHECK_POS( "Orig", xx1, xx2, orig )
	REGRESS_CHECK_INT( "LineType", xx1, xx2, lineType )
	if ( IsAngleClose( xx1->angle, xx2->angle ) ) {
		return CompareSegs( xx1->segs, xx1->segCnt, xx2->segs, xx2->segCnt );
	}
	// The same object can be stored with its rotation in the angle or in its
	// points: Properties moves it into the points (DescribeDraw()). Compare
	// where the segments are, rotated by each object's own angle.
	if ( xx1->segCnt != xx2->segCnt ) {
		REGRESS_CHECK_ANGLE( "Angle", xx1, xx2, angle )
	}
	trkSeg_p s1 = MyMalloc( xx1->segCnt * sizeof *s1 );
	trkSeg_p s2 = MyMalloc( xx2->segCnt * sizeof *s2 );
	memcpy( s1, xx1->segs, xx1->segCnt * sizeof *s1 );
	memcpy( s2, xx2->segs, xx2->segCnt * sizeof *s2 );
	CloneFilledDraw( xx1->segCnt, s1, FALSE );
	CloneFilledDraw( xx2->segCnt, s2, FALSE );
	RotateSegs( xx1->segCnt, s1, zero, xx1->angle );
	RotateSegs( xx2->segCnt, s2, zero, xx2->angle );
	wBool_t rc = CompareSegs( s1, xx1->segCnt, s2, xx2->segCnt );
	FreeFilledDraw( xx1->segCnt, s1 );
	FreeFilledDraw( xx2->segCnt, s2 );
	MyFree( s1 );
	MyFree( s2 );
	return rc;
}

static BOOL_T GetParamsDraw( int inx, track_p trk, coOrd pos,
                             trackParams_t * params )
{

	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
	if (inx != PARAMS_NODES ) { return FALSE; }
	DYNARR_RESET(coOrd,params->nodes);
	BOOL_T back = FALSE;
	switch (xx->segs[0].type) {
	case SEG_POLY: {
		if (xx->segs[0].u.p.polyType != POLYLINE) { return FALSE; }
		coOrd start,end;
		REORIGIN(start,xx->segs[0].u.p.pts[0].pt,xx->angle,xx->orig);
		REORIGIN(end,xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1].pt,xx->angle,xx->orig);
		params->ep = 1;
		if (FindDistance(pos,start)>FindDistance(pos,end)) { back = TRUE; }
		for (int i=0; i<xx->segs[0].u.p.cnt; i++) {
			DYNARR_APPEND(coOrd,params->nodes,xx->segs[0].u.p.cnt);
			if (back) {
				DYNARR_LAST(coOrd,params->nodes) = xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1
				                                   -i].pt;
			} else {
				DYNARR_LAST(coOrd,params->nodes) = xx->segs[0].u.p.pts[i].pt;
			}
			REORIGIN(DYNARR_LAST(coOrd,params->nodes),DYNARR_LAST(coOrd,params->nodes),
			         xx->angle,xx->orig);
		}
		params->lineOrig = DYNARR_N(coOrd,params->nodes,0);
		params->lineEnd = DYNARR_LAST(coOrd,params->nodes);
		return TRUE;
	}

	case SEG_STRLIN: {
		coOrd start,end;
		REORIGIN(start,xx->segs[0].u.l.pos[0],xx->angle,xx->orig);
		REORIGIN(end,xx->segs[0].u.l.pos[1],xx->angle,xx->orig);
		params->ep = 1;
		if (FindDistance(pos,start)>FindDistance(pos,end)) {
			back = TRUE;
		}
		for (int i=0; i<2; i++) {
			DYNARR_APPEND(coOrd,params->nodes,2);
			REORIGIN(DYNARR_LAST(coOrd,params->nodes),xx->segs[0].u.l.pos[back?1-i:i],
			         xx->angle,xx->orig);
		}
		params->lineOrig = DYNARR_N(coOrd,params->nodes,0);
		params->lineEnd = DYNARR_LAST(coOrd,params->nodes);
		return TRUE;
	}

	case SEG_CRVLIN: {
		coOrd start,end;
		Translate(&start,xx->segs[0].u.c.center,xx->segs[0].u.c.a0,
		          fabs(xx->segs[0].u.c.radius));
		REORIGIN(start,start,xx->angle,xx->orig);
		Translate(&end,xx->segs[0].u.c.center,xx->segs[0].u.c.a0+xx->segs[0].u.c.a1,
		          fabs(xx->segs[0].u.c.radius));
		REORIGIN(end,end,xx->angle,xx->orig);
		if (FindDistance(start,pos) > FindDistance(end,pos)) { back = TRUE; }
		if (fabs(xx->segs[0].u.c.radius) > 0.5) {
			double min_angle = R2D(2*acos(1.0-(0.025/fabs(
			                xx->segs[0].u.c.radius))));    //Error max is 0.025" (SF #550 --
			//0.1" produced a visibly faceted polyline once committed as real
			//editable geometry, not just a rendering subdivision)
			int number = (int) ceil(xx->segs[0].u.c.a1/min_angle);
			double arc_size = xx->segs[0].u.c.a1/number;
			for (int i=0; i<=number; i++) {
				DYNARR_APPEND(coOrd,params->nodes,number);
				if (back) {
					Translate(&DYNARR_LAST(coOrd,params->nodes),xx->segs[0].u.c.center,
					          xx->segs[0].u.c.a0+xx->segs[0].u.c.a1-(i*arc_size),
					          fabs(xx->segs[0].u.c.radius));
				} else {
					Translate(&DYNARR_LAST(coOrd,params->nodes),xx->segs[0].u.c.center,
					          xx->segs[0].u.c.a0+(i*arc_size),fabs(xx->segs[0].u.c.radius));
				}
				REORIGIN(DYNARR_LAST(coOrd,params->nodes),DYNARR_LAST(coOrd,params->nodes),
				         xx->angle,xx->orig);
			}
		} else {
			DYNARR_APPEND(coOrd,params->nodes,2);
			REORIGIN(DYNARR_LAST(coOrd,params->nodes),back?end:start,xx->angle,xx->orig);
			DYNARR_APPEND(coOrd,params->nodes,2);
			REORIGIN(DYNARR_LAST(coOrd,params->nodes),back?start:end,xx->angle,xx->orig);
		}
		params->lineOrig = DYNARR_N(coOrd,params->nodes,0);
		params->lineEnd = DYNARR_LAST(coOrd,params->nodes);
		params->ep = 1;
		return TRUE;
	}

	case SEG_BEZLIN: {
		{
			coOrd start,end;
			REORIGIN(start,xx->segs[0].u.b.pos[0],xx->angle,xx->orig);
			REORIGIN(end,xx->segs[0].u.b.pos[3],xx->angle,xx->orig);
			if (FindDistance(pos,start) < FindDistance(pos,end)) {
				params->ep = 0;
			} else { params->ep = 1; }
		}
		coOrd curr_pos = params->bezierPoints[(ptrdiff_t)params->ep*3];
		BOOL_T first = TRUE;
		for (int i = 0; i<xx->segs[0].bezSegs.cnt; i++) {
			trkSeg_p segPtr = &DYNARR_N(trkSeg_t,xx->segs[0].bezSegs,
			                            params->ep?xx->segs[0].bezSegs.cnt-1-i:i);
			if (segPtr->type == SEG_STRLIN) {
				back = FindDistance(segPtr->u.l.pos[0],
				                    curr_pos)>FindDistance(segPtr->u.l.pos[1],curr_pos);
				if (first) {
					first = FALSE;
					DYNARR_APPEND(coOrd,params->nodes,2);
					REORIGIN(DYNARR_LAST(coOrd,params->nodes),segPtr->u.l.pos[back],xx->angle,
					         xx->orig);
				}
				DYNARR_APPEND(coOrd,params->nodes,2);
				REORIGIN(DYNARR_LAST(coOrd,params->nodes),segPtr->u.l.pos[1-back],xx->angle,
				         xx->orig);
				curr_pos = DYNARR_LAST(coOrd,params->nodes);
			} else {
				coOrd start,end;
				Translate(&start,segPtr->u.c.center,segPtr->u.c.a0,segPtr->u.c.radius);
				Translate(&end,segPtr->u.c.center,segPtr->u.c.a0+segPtr->u.c.a1,
				          segPtr->u.c.radius);
				back = FindDistance(start,curr_pos)>FindDistance(end,curr_pos);
				if (fabs(segPtr->u.c.radius) > 0.2) {
					double min_angle = 360*acos(1.0-(0.025/fabs(
					                segPtr->u.c.radius)))/M_PI;    //Error max is 0.025"
					//(SF #550, see the matching comment above)
					int number = (int)ceil(segPtr->u.c.a1/min_angle);
					double arc_size = segPtr->u.c.a1/number;
					for (int j=1-first; j<number; j++) {
						DYNARR_APPEND(coOrd,params->nodes,number-first);
						if (back == params->ep) {
							Translate(&DYNARR_LAST(coOrd,params->nodes),segPtr->u.c.center,
							          segPtr->u.c.a0+(j*arc_size),fabs(segPtr->u.c.radius) );
						} else {
							Translate(&DYNARR_LAST(coOrd,params->nodes),segPtr->u.c.center,
							          segPtr->u.c.a0+segPtr->u.c.a1-(j*arc_size),fabs(segPtr->u.c.radius) );
						}
						REORIGIN(DYNARR_LAST(coOrd,params->nodes),DYNARR_LAST(coOrd,params->nodes),
						         xx->angle,xx->orig);
					}
					first = FALSE;
				} else {
					if (first) {
						first = FALSE;
						DYNARR_APPEND(coOrd,params->nodes,2);
						REORIGIN(DYNARR_LAST(coOrd,params->nodes),start,xx->angle,xx->orig);
					}
					DYNARR_APPEND(coOrd,params->nodes,1);
					REORIGIN(DYNARR_LAST(coOrd,params->nodes),end,xx->angle,xx->orig);
					first = FALSE;
				}
				curr_pos = DYNARR_LAST(coOrd,params->nodes);
			}
		}
		params->lineOrig = DYNARR_N(coOrd,params->nodes,0);
		params->lineEnd = DYNARR_LAST(coOrd,params->nodes);
		return TRUE;
	}

	default:
		return FALSE;
	}
	return FALSE;


}

static BOOL_T SplitDraw( track_p trk, coOrd pos, EPINX_T ep, track_p *leftover,
                         EPINX_T * ep0, EPINX_T * ep1 )
{
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);

	coOrd p0,p1;
	DIST_T d;
	BOOL_T polyline_trim = FALSE, new_last = ep;


	DYNARR_SET(trkSeg_t, tempSegs_da, 1);

	tempSegs(0).type = -1;

	switch (xx->segs[0].type) {
	case SEG_STRLIN:
	case SEG_BENCH:
	case SEG_TBLEDGE:
		REORIGIN(p0,xx->segs[0].u.l.pos[0],xx->angle,xx->orig);
		REORIGIN(p1,xx->segs[0].u.l.pos[1],xx->angle,xx->orig);
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).color = xx->segs[0].color;
		tempSegs(0).lineWidth = xx->segs[0].lineWidth;
		tempSegs(0).type = xx->segs[0].type;
		tempSegs(0).u.l.pos[0] = (1-ep)?p0:pos;
		tempSegs(0).u.l.pos[1] = (1-ep)?pos:p1;
		xx->segs[0].u.l.pos[0] = (1-ep)?pos:p0;
		xx->segs[0].u.l.pos[1] = (1-ep)?p1:pos;
		break;
	case SEG_CRVLIN:
	case SEG_FILCRCL: ;
		coOrd c;
		REORIGIN(c, xx->segs[0].u.c.center, xx->angle, xx->orig);
		coOrd c0,c1;
		if (xx->segs[0].type == SEG_FILCRCL ||
		    (xx->segs[0].type == SEG_CRVLIN && xx->segs[0].u.c.a1 >= 360.0)) {
			Translate(&c0,c,FindAngle(c,pos),xx->segs[0].u.c.radius);
			xx->segs[0].type = SEG_CRVLIN;
			xx->segs[0].u.c.a0 = FindAngle(c,c0);
			xx->segs[0].u.c.a1 = 355.0;
		} else {
			Translate(&c0,c,xx->segs[0].u.c.a0+xx->angle,xx->segs[0].u.c.radius);
			Translate(&c1,c,xx->segs[0].u.c.a1+xx->segs[0].u.c.a0+xx->angle,
			          xx->segs[0].u.c.radius);
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			tempSegs(0).color = xx->segs[0].color;
			tempSegs(0).lineWidth = xx->segs[0].lineWidth;
			tempSegs(0).type = SEG_CRVLIN;
			tempSegs(0).u.c.center = c;
			tempSegs(0).u.c.radius = xx->segs[0].u.c.radius;
			if (ep) {
				tempSegs(0).u.c.a0 = FindAngle(c,c0);
				tempSegs(0).u.c.a1 = NormalizeAngle(FindAngle(c,pos)-tempSegs(0).u.c.a0);
			} else {
				tempSegs(0).u.c.a0 = FindAngle(c,pos);
				tempSegs(0).u.c.a1 = NormalizeAngle(FindAngle(c,c1)-tempSegs(0).u.c.a0);
			}
			xx->segs[0].u.c.center = c;
			if (ep) {
				xx->segs[0].u.c.a0 = FindAngle(c,pos);
				xx->segs[0].u.c.a1 = NormalizeAngle(FindAngle(c,c1)-xx->segs[0].u.c.a0);
			} else {
				xx->segs[0].u.c.a0 = FindAngle(c,c0);
				xx->segs[0].u.c.a1 = NormalizeAngle(FindAngle(c,pos)-xx->segs[0].u.c.a0);
			}
		}
		break;
	case SEG_POLY:
	case SEG_FILPOLY:
		d = DIST_INF;
		DIST_T dd;
		BOOL_T onPoint = FALSE;
//				BOOL_T closeSeg = FALSE;
		coOrd end;
		int polyInx = -1;
		for ( int inx=0; inx<xx->segs[0].u.p.cnt-1; inx++ ) {
			p0 = pos;
			coOrd pl0,pl1;
			REORIGIN(pl0,xx->segs[0].u.p.pts[inx].pt,xx->angle,xx->orig);
			REORIGIN(pl1,xx->segs[0].u.p.pts[inx+1].pt,xx->angle,xx->orig);
			dd = LineDistance( &p0, pl0, pl1 );
			if ( d > dd ) {
				d = dd;
				if (IsClose(FindDistance(pos,pl1))) {
					polyInx = inx;
					REORIGIN(pos,xx->segs[0].u.p.pts[inx].pt,xx->angle,xx->orig);
					onPoint = TRUE;
					break;
				} else if (IsClose(FindDistance(pos,pl1))) {
					polyInx = inx+1;
					REORIGIN(pos,xx->segs[0].u.p.pts[inx+1].pt,xx->angle,xx->orig);
					onPoint=TRUE;
					break;
				} else {
					if (!IsClose(d)) { continue; }
					polyInx = inx;
					pos = p0;
					break;
				}
			}
		}
		//If Closed, look at closing line
		if ( !onPoint && (xx->segs[0].u.p.polyType != POLYLINE)) {
			coOrd pl0,pl1;
			p0 = pos;
			REORIGIN(pl0,xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1].pt,xx->angle,xx->orig);
			REORIGIN(pl1,xx->segs[0].u.p.pts[0].pt,xx->angle,xx->orig);
			dd = LineDistance( &p0, pl0, pl1 );
			if (d > dd) {
				d = dd;
				if (IsClose(d)) {
					polyInx = xx->segs[0].u.p.cnt-1;
//							closeSeg=TRUE;
					pos = p0;
				}
			}
		}
		//If Closed, split into a PolyLine
		if (xx->segs[0].u.p.polyType != POLYLINE) {
			if (!IsClose(d)) {
				*leftover = NULL;
				return FALSE;
			}
			end = pos;
			REORIGIN(end,end,xx->angle,xx->orig);

			trkSeg_t temp;  //Buffer for expanded array
			temp.u.p.cnt = xx->segs[0].u.p.cnt + 2 - onPoint;
			temp.u.p.pts = MyMalloc(temp.u.p.cnt*sizeof(pts_t));
			int j = 0;
			temp.u.p.pts[j].pt = end;
			temp.u.p.pts[j].pt_type = wPolyLineStraight;
			j++;
			/* After split */
			for (int i=polyInx+1; i<=xx->segs[0].u.p.cnt-1; i++,j++) {
				temp.u.p.pts[j] = xx->segs[0].u.p.pts[i];
				REORIGIN(temp.u.p.pts[j].pt,temp.u.p.pts[j].pt,xx->angle,xx->orig);
			}
			/* Before split */
			for (int i=0; i<=polyInx; i++,j++) {
				temp.u.p.pts[j] = xx->segs[0].u.p.pts[i];
				REORIGIN(temp.u.p.pts[j].pt,temp.u.p.pts[j].pt,xx->angle,xx->orig);
			}
			if (!onPoint) {
				temp.u.p.pts[temp.u.p.cnt-1].pt = end;
			}
			temp.u.p.pts[temp.u.p.cnt-1].pt_type = wPolyLineStraight;

			//Swap Pts Array into existing track
			MyFree(xx->segs[0].u.p.pts);
			xx->segs[0].u.p.pts = temp.u.p.pts;
			xx->segs[0].u.p.cnt = temp.u.p.cnt;
			xx->segs[0].u.p.polyType = POLYLINE;
			break;
		}
		//Check if on an end-point -> reject
		if ((polyInx <= 0 || polyInx >= xx->segs[0].u.p.cnt-1) && onPoint ) {
			*leftover = NULL;
			return FALSE;
		}
		if (polyInx == 0 || (polyInx == 1 && onPoint )) {
			//Between First End and Next -> Trim end
			end = xx->segs[0].u.p.pts[0].pt;
			REORIGIN(end,end,xx->angle,xx->orig);
			if (onPoint) {
				for (int i=0; i< xx->segs[0].u.p.cnt-1; i++) {
					xx->segs[0].u.p.pts[i] = xx->segs[0].u.p.pts[i+1];
					REORIGIN(xx->segs[0].u.p.pts[i].pt,xx->segs[0].u.p.pts[i].pt,xx->angle,
					         xx->orig);
				}
				--xx->segs[0].u.p.cnt;
			} else {
				xx->segs[0].u.p.pts[0].pt = pos;
				for (int i=1; i< xx->segs[0].u.p.cnt; i++) {
					REORIGIN(xx->segs[0].u.p.pts[i].pt,xx->segs[0].u.p.pts[i].pt,xx->angle,
					         xx->orig);
				}
			}
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			tempSegs(0).color = xx->segs[0].color;
			tempSegs(0).lineWidth = xx->segs[0].lineWidth;
			tempSegs(0).type = SEG_STRLIN;
			tempSegs(0).u.l.pos[0] = pos;
			tempSegs(0).u.l.pos[1] = end;
			polyline_trim = TRUE;
			new_last = FALSE;
		} else if (polyInx == xx->segs[0].u.p.cnt-2) {
			//Between second last and last -> Trim the other end
			end = xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1].pt;
			REORIGIN(end,end,xx->angle,xx->orig);
			if (onPoint) {
				--xx->segs[0].u.p.cnt;
				for (int i=0; i<xx->segs[0].u.p.cnt; i++) {
					REORIGIN(xx->segs[0].u.p.pts[i].pt,xx->segs[0].u.p.pts[i].pt,xx->angle,
					         xx->orig);
				}
			} else {
				xx->segs[0].u.p.pts[xx->segs[0].u.p.cnt-1].pt = pos;
				for (int i=0; i<xx->segs[0].u.p.cnt; i++) {
					REORIGIN(xx->segs[0].u.p.pts[i].pt,xx->segs[0].u.p.pts[i].pt,xx->angle,
					         xx->orig);
				}
			}
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			tempSegs(0).color = xx->segs[0].color;
			tempSegs(0).lineWidth = xx->segs[0].lineWidth;
			tempSegs(0).type = SEG_STRLIN;
			tempSegs(0).u.l.pos[0] = end;
			tempSegs(0).u.l.pos[1] = pos;
			polyline_trim = TRUE;
			new_last = TRUE;
		} else {
			//Check that new line will have >=3 spots if not -> reject
			if (xx->segs[0].u.p.cnt >3) {
				DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
				tempSegs(0).color = xx->segs[0].color;
				tempSegs(0).lineWidth = xx->segs[0].lineWidth;
				tempSegs(0).type = SEG_POLY;
				tempSegs(0).u.p.polyType = POLYLINE;
				if (1-ep) {
					tempSegs(0).u.p.cnt = xx->segs[0].u.p.cnt - polyInx;
				} else {
					tempSegs(0).u.p.cnt = polyInx + 2 - onPoint;
				}
				tempSegs(0).u.p.pts = MyMalloc(tempSegs(0).u.p.cnt*sizeof(pts_t));
				int j = 0;
				if (1-ep) {
					tempSegs(0).u.p.pts[0].pt=pos;
					tempSegs(0).u.p.pts[0].pt_type = wPolyLineStraight;
					j = 1;
					for (int i=polyInx+1; i<xx->segs[0].u.p.cnt; i++,j++) {
						tempSegs(0).u.p.pts[j] = xx->segs[0].u.p.pts[i];
						REORIGIN(tempSegs(0).u.p.pts[j].pt,tempSegs(0).u.p.pts[j].pt,xx->angle,
						         xx->orig);
					}
				} else {
					for (int i=0; i<=polyInx+1; i++,j++) {
						tempSegs(0).u.p.pts[j] = xx->segs[0].u.p.pts[i];
						REORIGIN(tempSegs(0).u.p.pts[j].pt,tempSegs(0).u.p.pts[j].pt,xx->angle,
						         xx->orig);
					}
					if (!onPoint) {
						tempSegs(0).u.p.pts[tempSegs(0).u.p.cnt-1].pt = pos;
						tempSegs(0).u.p.pts[tempSegs(0).u.p.cnt-1].pt_type = wPolyLineStraight;
					}
				}
			} else {
				*leftover = NULL;
				return FALSE;
			}
			polyline_trim = TRUE;
			new_last = 1-ep;
			int new_cnt, old_cnt = xx->segs[0].u.p.cnt;
			if (1-ep) {
				new_cnt =  polyInx + 2 - onPoint;
			} else {
				new_cnt = xx->segs[0].u.p.cnt-polyInx;
			}
			pts_t * newpts = MyMalloc(new_cnt*sizeof(pts_t));
			int j = 0;
			if (1-ep) {
				for (int i = 0; i<polyInx+1; i++,j++) {
					newpts[j] = xx->segs[0].u.p.pts[i];
					REORIGIN(newpts[j].pt,newpts[i].pt,xx->angle,xx->orig);
				}
				if (!onPoint) {
					newpts[new_cnt-1].pt = pos;
					newpts[new_cnt-1].pt_type = wPolyLineStraight;
				}
			} else {
				newpts[0].pt = pos;
				newpts[0].pt_type = wPolyLineStraight;
				j = 1;
				for (int i=polyInx+1; i<old_cnt; i++,j++) {
					newpts[j] = xx->segs[0].u.p.pts[i];
					REORIGIN(newpts[j].pt,newpts[j].pt,xx->angle,xx->orig);
				}
			}
			MyFree(xx->segs[0].u.p.pts);
			xx->segs[0].u.p.cnt = new_cnt;
			xx->segs[0].u.p.pts = newpts;
		}
		break;
	default:
		return FALSE;
	}
	*leftover = NULL;
	if ((unsigned char)tempSegs(0).type != (unsigned char) -1) {
		*leftover = MakeDrawFromSeg( zero, 0.0, &tempSegs(0) );
		struct extraDataDraw_t * yy = GET_EXTRA_DATA(*leftover, T_DRAW,
		                              extraDataDraw_t);
		yy->lineType = xx->lineType;
		if (tempSegs(0).type == SEG_POLY && tempSegs(0).u.p.pts)  {
			MyFree(tempSegs(0).u.p.pts);
			tempSegs(0).u.p.cnt = 0;
			tempSegs(0).u.p.pts = NULL;
		}
	}

	if (*leftover) {
		//Polyline sets new_last to the end of the extra
		if (polyline_trim && (ep != new_last)) {
			*leftover = trk;
		}
	}
	xx->orig = zero;
	xx->angle = 0.0;
	ComputeDrawBoundingBox(trk);
	*ep0 = 1-ep;
	*ep1 = ep;
	return TRUE;
}

// Cap on how far a polygon/polyline vertex offset (SEG_POLY/SEG_FILPOLY case
// below) can extend past a naive miter join, to avoid the classic unbounded
// spike/self-crossing failure mode at sharp corners (SF #560) -- same fix
// SVG/PostScript stroke rendering uses (their default miterLimit is 4).
#define PARALLEL_MITER_LIMIT (4.0)

static BOOL_T MakeParallelDraw(
        track_p trk,
        coOrd pos,
        DIST_T sep,
        DIST_T factor,
        track_p * newTrkR,
        coOrd * p0R,
        coOrd * p1R,
        BOOL_T track)
{
	if (track) { return FALSE; }
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);

	ANGLE_T angle;
	DIST_T rad;

	DYNARR_SET(trkSeg_t, tempSegs_da, 1);

	switch (xx->segs[0].type) {
	case SEG_STRLIN:
		angle = NormalizeAngle(FindAngle(xx->segs[0].u.l.pos[0],
		                                 xx->segs[0].u.l.pos[1])+xx->angle);
		if ( NormalizeAngle( FindAngle( xx->segs[0].u.l.pos[0],
		                                pos ) - angle ) < 180.0 ) {
			angle += 90;
		} else {
			angle -= 90;
		}
		coOrd p0,p1;
		REORIGIN(p0,xx->segs[0].u.l.pos[0],xx->angle,xx->orig);
		REORIGIN(p1,xx->segs[0].u.l.pos[1],xx->angle,xx->orig);
		Translate(&p0,p0, angle, sep);
		Translate(&p1,p1, angle, sep);
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).color = xx->segs[0].color;
		tempSegs(0).lineWidth = xx->segs[0].lineWidth;
		tempSegs(0).type = SEG_STRLIN;
		tempSegs(0).u.l.pos[0] = p0;
		tempSegs(0).u.l.pos[1] = p1;
		if (newTrkR) {
			*newTrkR = MakeDrawFromSeg( zero, 0.0, &tempSegs(0) );
			struct extraDataDraw_t * yy = GET_EXTRA_DATA(*newTrkR, T_DRAW, extraDataDraw_t);
			yy->lineType = xx->lineType;
		}

		if ( p0R ) { *p0R = p0; }
		if ( p1R ) { *p1R = p1; }
		return TRUE;
		break;
	case SEG_CRVLIN:
	case SEG_FILCRCL:;
		coOrd c;
		REORIGIN(c, xx->segs[0].u.c.center, xx->angle, xx->orig);
		rad = FindDistance( pos, c );
		if ( rad > xx->segs[0].u.c.radius ) {
			rad = xx->segs[0].u.c.radius + sep;
		} else {
			rad = xx->segs[0].u.c.radius - sep;
		}
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).color = xx->segs[0].color;
		tempSegs(0).lineWidth = xx->segs[0].lineWidth;
		tempSegs(0).type = SEG_CRVLIN;
		tempSegs(0).u.c.center = c;
		tempSegs(0).u.c.radius = rad;
		tempSegs(0).u.c.a0 = xx->segs[0].u.c.a0 + xx->angle;
		tempSegs(0).u.c.a1 = xx->segs[0].u.c.a1;
		if (newTrkR) {
			*newTrkR = MakeDrawFromSeg( zero, 0.0, &tempSegs(0) );
			struct extraDataDraw_t * yy = GET_EXTRA_DATA(*newTrkR, T_DRAW, extraDataDraw_t);
			yy->lineType = xx->lineType;
		}
		if ( p0R ) { PointOnCircle( p0R, xx->segs[0].u.c.center, rad, xx->segs[0].u.c.a0 ); }
		if ( p1R ) { PointOnCircle( p1R, xx->segs[0].u.c.center, rad, xx->segs[0].u.c.a0+xx->segs[0].u.c.a1 ); }
		return TRUE;
		break;
	case SEG_POLY:
	case SEG_FILPOLY:
		pos.x -= xx->orig.x;
		pos.y -= xx->orig.y;
		Rotate( &pos, zero, -xx->angle );
		coOrd p = pos;
		int inx2;
		angle = NormalizeAngle(GetAngleSegs(1,&xx->segs[0],&p,NULL,NULL,NULL,&inx2,
		                                    NULL)+xx->angle);
		if ( NormalizeAngle( FindAngle( p, pos ) - angle ) < 180.0 ) {
			angle = +90.0;
		} else {
			angle = -90.0;
		}
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).color = xx->segs[0].color;
		tempSegs(0).lineWidth = xx->segs[0].lineWidth;
		tempSegs(0).type = SEG_POLY;
		tempSegs(0).u.p.polyType = xx->segs[0].type==SEG_POLY?xx->segs[0].u.p.polyType:
		                           POLYLINE;
		tempSegs(0).u.p.pts = memdup( xx->segs[0].u.p.pts,
		                              xx->segs[0].u.p.cnt*sizeof (pts_t) );
		tempSegs(0).u.p.cnt = xx->segs[0].u.p.cnt;
		ANGLE_T a,b;
		for (int i=0; i<xx->segs[0].u.p.cnt; i++) {
			REORIGIN(tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[i].pt,xx->angle,
			         xx->orig);
		}
		for (int i=0; i<xx->segs[0].u.p.cnt; i++) {
			if (xx->segs[0].u.p.polyType == POLYLINE) {
				if (i==0) {
					a = FindAngle(tempSegs(0).u.p.pts[0].pt,tempSegs(0).u.p.pts[1].pt);
					b = 0;
				} else if (i==xx->segs[0].u.p.cnt-1) {
					a = NormalizeAngle(FindAngle(tempSegs(0).u.p.pts[i].pt,
					                             tempSegs(0).u.p.pts[i-1].pt)+180.0);
					b = 0;
				} else {
					a = FindAngle(tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[i+1].pt);
					b = DifferenceBetweenAngles(a,FindAngle(tempSegs(0).u.p.pts[i].pt,
					                                        tempSegs(0).u.p.pts[i-1].pt)+180.0)/2;
					a = a + b;
				}
			} else {
				if (i==0) {
					a = FindAngle(tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[i+1].pt);
					b = DifferenceBetweenAngles(a,FindAngle(tempSegs(0).u.p.pts[i].pt,
					                                        tempSegs(0).u.p.pts[xx->segs[0].u.p.cnt-1].pt)+180.0)/2;
					a = a+b;
				} else if (i==xx->segs[0].u.p.cnt-1) {
					a = FindAngle(tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[0].pt);
					b = DifferenceBetweenAngles(a,FindAngle(tempSegs(0).u.p.pts[i].pt,
					                                        tempSegs(0).u.p.pts[i-1].pt)+180.0)/2;
					a = a+b;
				} else {
					a = FindAngle(tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[i+1].pt);
					b = DifferenceBetweenAngles(a,FindAngle(tempSegs(0).u.p.pts[i].pt,
					                                        tempSegs(0).u.p.pts[i-1].pt)+180.0)/2;
					a = a+b;
				}
			}

			DIST_T miterDist = fabs(sep/cos(D2R(b)));
			DIST_T miterMax = fabs(sep)*PARALLEL_MITER_LIMIT;
			if (miterDist > miterMax) { miterDist = miterMax; }
			Translate(&tempSegs(0).u.p.pts[i].pt,tempSegs(0).u.p.pts[i].pt,a+angle,
			          miterDist);
		}
		if (newTrkR) {
			*newTrkR = MakeDrawFromSeg( zero, 0.0, &tempSegs(0) );
			struct extraDataDraw_t * yy = GET_EXTRA_DATA(*newTrkR, T_DRAW, extraDataDraw_t);
			yy->lineType = xx->lineType;
			if (tempSegs(0).u.p.pts) { MyFree(tempSegs(0).u.p.pts); }
		}
		if (p0R) { *p0R = tempSegs(0).u.p.pts[0].pt; }
		if (p1R) { *p1R = tempSegs(0).u.p.pts[tempSegs(0).u.p.cnt-1].pt; }
		return TRUE;
		break;
	default:
		return FALSE;
	}
	return FALSE;
}

static trackCmd_t drawCmds = {
	"DRAW",
	DrawDraw,
	DistanceDraw,
	DescribeDraw,
	DeleteDraw,
	WriteDraw,
	ReadDraw,
	MoveDraw,
	RotateDraw,
	RescaleDraw,
	NULL,
	GetAngleDraw, /* getAngle */
	SplitDraw, /* split */
	NULL, /* traverse */
	EnumerateDraw,
	NULL, /* redraw */
	NULL, /* trim */
	NULL, /* merge */
	ModifyDraw,
	NULL, /* getLength */
	GetParamsDraw, /* getTrackParams */
	NULL, /* moveEndPt */
	QueryDraw, /* query */
	UngroupDraw,
	FlipDraw,
	NULL,
	NULL,
	NULL,
	MakeParallelDraw, /*Parallel*/
	NULL,
	RebuildDraw, /* rebuildSegs */
	ReplayDraw,
	StoreDraw,
	NULL,
	CompareDraw,
	ReleaseDraw,
	KeepDraw
};

EXPORT BOOL_T OnTableEdgeEndPt( track_p trk, coOrd * pos )
{
	track_p trk1;
	struct extraDataDraw_t *xx;
	coOrd pos1 = *pos;

	ignoredTableEdge = trk;
	trk1 = OnTrack( &pos1, FALSE, FALSE );
	if (trk1 != NULL &&
	    GetTrkType(trk1) == T_DRAW) {
		ignoredTableEdge = NULL;
		xx = GET_EXTRA_DATA(trk1, T_DRAW, extraDataDraw_t);
		if (xx->segCnt < 1) {
			return FALSE;
		}
		if (xx->segs[0].type == SEG_TBLEDGE) {
			if ( IsClose( FindDistance( *pos, xx->segs[0].u.l.pos[0] ) ) ) {
				*pos = xx->segs[0].u.l.pos[0];
				return TRUE;
			} else if ( IsClose( FindDistance( *pos, xx->segs[0].u.l.pos[1] ) ) ) {
				*pos = xx->segs[0].u.l.pos[1];
				return TRUE;
			}
		}
	}
	ignoredTableEdge = NULL;
	return FALSE;
}

EXPORT BOOL_T GetClosestEndPt( track_p trk, coOrd * pos)
{
	struct extraDataDraw_t *xx;
	DIST_T dd0,dd1;
	coOrd p00, p0 = {0}, p1 = {0};

	if (GetTrkType(trk) == T_DRAW) {
		ignoredTableEdge = NULL;
		xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
		if (xx->segCnt < 1) {
			return FALSE;
		}
		p00 = *pos;
		Rotate(&p00,xx->orig,-xx->angle);
		p00.x -= xx->orig.x;
		p00.y -= xx->orig.y;
		switch (xx->segs[0].type) {
		case SEG_CRVLIN:
			PointOnCircle( &p0, xx->segs[0].u.c.center, fabs(xx->segs[0].u.c.radius),
			               xx->segs[0].u.c.a0 );
			dd0 = FindDistance( p00, p0);
			PointOnCircle( &p1, xx->segs[0].u.c.center, fabs(xx->segs[0].u.c.radius),
			               xx->segs[0].u.c.a0 + xx->segs[0].u.c.a1);
			dd1 = FindDistance( p00, p1);
			break;
		case SEG_STRLIN:
			dd0 = FindDistance( p00, xx->segs[0].u.l.pos[0]);
			p0 = xx->segs[0].u.l.pos[0];
			dd1 = FindDistance( p00, xx->segs[0].u.l.pos[1]);
			p1 = xx->segs[0].u.l.pos[1];
			break;
		case SEG_BEZLIN:
			dd0 = FindDistance( p00, xx->segs[0].u.b.pos[0]);
			p0 = xx->segs[0].u.b.pos[0];
			dd1 = FindDistance( p00, xx->segs[0].u.b.pos[3]);
			p1 = xx->segs[0].u.b.pos[3];
			break;
		default:
			return FALSE;
		}
		p0.x += xx->orig.x;
		p0.y += xx->orig.y;
		Rotate(&p0,xx->orig,xx->angle);
		p1.x += xx->orig.x;
		p1.y += xx->orig.y;
		Rotate(&p1,xx->orig,xx->angle);
	} else if (GetTrkType(trk) == T_BZRLIN) {
		struct extraDataBezier_t *xxb = GET_EXTRA_DATA(trk, T_BZRLIN,
		                                extraDataBezier_t);
		p00 = *pos;
		p0 = xxb->pos[0];
		p1 = xxb->pos[3];
		dd0 = FindDistance(p00,p0);
		dd1 = FindDistance(p00,p1);
	} else {
		return FALSE;
	}
	if (dd0>dd1) {
		* pos = p1;
		return TRUE;
	} else {
		* pos = p0;
		return TRUE;
	}
}


static drawContext_t drawCmdContext = {
	InfoMessage,
	DoRedraw,
	&mainD,
	OP_LINE
};

static long benchChoice;
static long benchOrient;
static wIndex_t dimArrowSize;
/** Color of the object being drawn; set from the active style group */
wDrawColor lineColor = 1;
LWIDTH_T lineWidth = 0;
wDrawColor benchColor;
/** Backing variables of the line and fill color controls (SF #687) */
static wDrawColor drawLineColor;
static wDrawColor fillColor;

// fields used before drawing starts (during C_START)
static paramGroup_t linestylePG;

// if the name is linewidth, special parsing of the entered value is used: negative values stand for width in pixels
static paramData_t linestylePLs[] = {
	{ PD_FLOAT, &lineWidth, "linewidth", PDO_DIM, &r100_100, .group =&linestylePG},
	{ PD_COLORLIST, &drawLineColor, "linecolor", 0, NULL, .group = &linestylePG },
};
static paramGroup_t linestylePG = { "linestyle", PGO_FULLDIALOGFROMBUILDER, linestylePLs, COUNT(linestylePLs) };

static paramGroup_t dimensionlinePG;
static paramData_t dimensionlinePLs[] = {
	{ PD_COMBOLIST, &dimArrowSize, "arrowsize", PGO_FULLDIALOGFROMBUILDER|PDO_LISTINDEX, .group = &dimensionlinePG}
};
static paramGroup_t dimensionlinePG = { "dimensionstyle", PGO_FULLDIALOGFROMBUILDER, dimensionlinePLs, COUNT(dimensionlinePLs) };
#define DIMENSION_ARROW  0

static paramGroup_t filledobjectPG;
static paramData_t filledobjectPLs[] = {
	{ PD_COLORLIST, &fillColor, "fillcolor", 0, NULL, .group = &filledobjectPG },
};
static paramGroup_t filledobjectPG = { "filledobject", PGO_FULLDIALOGFROMBUILDER, filledobjectPLs, COUNT(filledobjectPLs) };

static paramGroup_t benchstylePG;
static paramData_t	benchstylePLs[] = {
	{ PD_COLORLIST, &benchColor, "benchcolor", 0, NULL, .group = &benchstylePG },
	{ PD_COMBOLIST, &benchChoice, "benchlist", PDO_NOPREF | PDO_LISTINDEX, .group = &benchstylePG },
	{ PD_COMBOLIST, &benchOrient, "benchorient", PDO_NOPREF | PDO_LISTINDEX, .group = &benchstylePG },
};
static paramGroup_t benchstylePG = { "benchstyle", PGO_FULLDIALOGFROMBUILDER, benchstylePLs, COUNT(benchstylePLs) };
#define BENCH_COLOR 0
#define BENCH_CHOICE 1
#define BENCH_ORIENTATION 2

// fields used when drawing is done
static paramGroup_t linedataPG;
static paramData_t linedataPLs[] = {
	{ PD_FLOAT, &drawCmdContext.length, "linelength", PDO_DIM | BO_ENTER, &r0_10000, .group = &linedataPG },
	{ PD_FLOAT, &drawCmdContext.angle, "lineangle", BO_ENTER, &r360_360, .group = &linedataPG },
};
static paramGroup_t linedataPG = { "linedata", PGO_FULLDIALOGFROMBUILDER, linedataPLs, COUNT(linedataPLs) };

static paramGroup_t curvedataPG;
static paramData_t curvedataPLs[] = {
	{ PD_FLOAT, &drawCmdContext.angle, "curveangle",  BO_ENTER, &r360_360, .group=&curvedataPG },
	{ PD_FLOAT, &drawCmdContext.radius, "curveradius", PDO_DIM | BO_ENTER, &r0_10000, .group=&curvedataPG }
};
static paramGroup_t curvedataPG = { "curvedata", PGO_FULLDIALOGFROMBUILDER, curvedataPLs, COUNT(curvedataPLs) };

static paramGroup_t circledataPG;
static paramData_t circledataPLs[] = {
	{ PD_FLOAT, &drawCmdContext.radius, "circledrawradius", PDO_DIM | BO_ENTER, &r0_10000, .group = &circledataPG }
};
static paramGroup_t circledataPG = { "circledata", PGO_FULLDIALOGFROMBUILDER, circledataPLs, COUNT(circledataPLs) };

static paramGroup_t polygondataPG;
static paramData_t polygondataPLs[] = {
	{ PD_FLOAT, &drawCmdContext.length, "polygonlength", PDO_DIM | BO_ENTER, &r0_10000, .group = &polygondataPG },
	{ PD_FLOAT, &drawCmdContext.angle, "polygonangle",  BO_ENTER, &r360_360, .group = &polygondataPG },
};
static paramGroup_t polygondataPG = { "polygondata", PGO_FULLDIALOGFROMBUILDER, polygondataPLs, COUNT(polygondataPLs) };

static paramGroup_t boxdataPG;
static paramData_t boxdataPLs[] = {
	{ PD_FLOAT, &drawCmdContext.length, "boxlength", PDO_DIM | BO_ENTER, &r0_10000, .group = &boxdataPG },
	{ PD_FLOAT, &drawCmdContext.width, "boxwidth", PDO_DIM | BO_ENTER, &r0_10000, .group = &boxdataPG },
};
static paramGroup_t boxdataPG = { "boxdata",  PGO_FULLDIALOGFROMBUILDER, boxdataPLs, COUNT(boxdataPLs) };

//static char * objectName[] = {
//	N_("Straight"),
//	N_("Dimension"),
//	N_("Lumber"),
//	N_("Table Edge"),
//	N_("Curved"),
//	N_("Curved"),
//	N_("Curved"),
//	N_("Curved"),
//	N_("Circle"),
//	N_("Circle"),
//	N_("Circle"),
//	N_("Box"),
//	N_("Polygon"),
//	N_("Filled Circle"),
//	N_("Filled Circle"),
//	N_("Filled Circle"),
//	N_("Filled Box"),
//	N_("Filled Polygon"),
//	N_("Bezier Line"),
//	N_("Polyline"),
//	NULL
//};


#define MAX_CONTROLS 5
#define MAX_LABELS 4
#define OBJECT_LABEL_SIZE 40

static STATUS_T HandleStartCommand(wAction_t action, BOOL_T* infoSubst);
static STATUS_T HandleMouseEvents(wAction_t action, coOrd pos);
static STATUS_T HandleMouseUpEvents(wControl_p* controls, char** labels,
                                    wAction_t action, coOrd pos, BOOL_T* infoSubst);
static STATUS_T HandleSpecialCommands(wAction_t action, coOrd pos);

static void SetupOperationControls(void);
static void SetupLineControls(void);
static void SetupFillControls(void);
static void SetupBenchControls(void);
static void SetupDimLineControls(void);
static void SetupPostDrawControls(BOOL_T* infoSubst);
static void SetupCircleControls(void);
static void SetupCurveControls(void);
static void SetupLineAndPolyControls(void);
static void SetupBoxControls(void);

static void PopulateDimArrowSizeList(void);

static void InitializeBenchLists(void);

static void UpdateBenchOrientation(void);

static void ConfigureLineColor(void);

static void CreateDrawControls(paramGroup_p pg);


static STATUS_T CmdDraw( wAction_t action, coOrd pos )
{
	static BOOL_T drawInfoSubst = FALSE;
	wControl_p controls[MAX_CONTROLS];				//Always needs a NULL last entry
	char * labels[MAX_LABELS];

	switch (action&0xFF) {

	case C_START:
		return(HandleStartCommand(action, &drawInfoSubst));

		return C_CONTINUE;

	case wActionLDown:
		ConfigureLineColor();
		if ( drawInfoSubst ) {
			InfoDefaultControls();
			drawInfoSubst = FALSE;
		}
		__attribute__((fallthrough));
	case wActionLDrag:
		FormFetchData(&linestylePG);
		__attribute__((fallthrough));
	case wActionMove:
	case wActionRDown:
	case wActionRDrag:
		return(HandleMouseEvents(action, pos));

	case wActionLUp:
	case wActionRUp:
		return HandleMouseUpEvents(controls, labels, action, pos, &drawInfoSubst);

	case C_CANCEL:
	case C_TEXT:
	case C_OK:
	case C_CONFIRM:
	case C_FINISH:
	case C_REDRAW:
	case C_CMDMENU:
		return(HandleSpecialCommands(action, pos));
	default:
		return C_CONTINUE;
	}
}

static STATUS_T
HandleStartCommand(wAction_t action, BOOL_T* infoSubst)
{
	drawCmdContext.Op = (wIndex_t)VP2L(commandContext);
	if (drawCmdContext.Op < 0 || drawCmdContext.Op > OP_LAST) {
		NoticeMessage("cmdDraw: Op %d", _("Ok"), NULL, drawCmdContext.Op);
		drawCmdContext.Op = OP_LINE;
	}

	SetAllTrackSelect(FALSE);
	*infoSubst = TRUE;

	SetupOperationControls();

	if (drawCmdContext.Op == OP_BEZLIN) {
		wAction_t act2 = action | (bezCmdCreateLine << 8);
		return CmdBezCurve(act2, (coOrd) { 0, 0 });
	}
	DrawGeomMouse(C_START, (coOrd) { 0, 0 }, &drawCmdContext);

	return(C_CONTINUE);
}

static void SetupOperationControls()
{
	switch (drawCmdContext.Op) {
	case OP_LINE:
	case OP_CURVE1:
	case OP_CURVE2:
	case OP_CURVE3:
	case OP_CURVE4:
	case OP_CIRCLE2:
	case OP_CIRCLE3:
	case OP_BEZLIN:
	case OP_BOX:
	case OP_POLY:
	case OP_POLYLINE:
		SetupLineControls();
		break;

	case OP_FILLCIRCLE2:
	case OP_FILLCIRCLE3:
	case OP_FILLBOX:
	case OP_FILLPOLY:
		SetupFillControls();
		break;

	case OP_BENCH:
		SetupBenchControls();
		break;

	case OP_DIMLINE:
		SetupDimLineControls();
		break;
	case OP_TBLEDGE:
		InfoMessage(_("Drag to create Table Edge"));
		return;
	default:
		InfoDefaultControls();
		infoSubst = FALSE;
	}
}

#define PAGE_PRE_LINE "linestyle"
#define PAGE_PRE_FILLED "filledobject"
#define PAGE_PRE_BENCH "benchstyle"
#define PAGE_PRE_DIMENSION "dimensionstyle"


static void SetupLineControls()
{
	CreateDrawControls(&linestylePG);

	FormLoadControls(&linestylePG);
	InfoSetControls(mainW, PAGE_PRE_LINE);
}

static void SetupFillControls()
{
	CreateDrawControls(&filledobjectPG);

	FormLoadControls(&filledobjectPG);
	InfoSetControls(mainW, PAGE_PRE_FILLED);

	filledobjectPLs[0].option &= ~PDO_NORECORD;
}

static void SetupBenchControls()
{
	CreateDrawControls(&benchstylePG);

	InitializeBenchLists();
	FormLoadControls(&benchstylePG);
	UpdateBenchOrientation();

	InfoSetControls(mainW, PAGE_PRE_BENCH);
}

static void SetupDimLineControls()
{
	CreateDrawControls(&dimensionlinePG);

	PopulateDimArrowSizeList();
	FormLoadControls(&dimensionlinePG);
	InfoSetControls(mainW, PAGE_PRE_DIMENSION);

	dimensionlinePLs[0].option &= ~PDO_NORECORD;
}

static void CreateDrawControls(paramGroup_p pg)
{
	paramData_p paramPLs = pg->paramPtr;

	if (paramPLs[0].control == NULL) {
		FormRegister( pg );
		FormCreateControls(pg);
	}
}

static void PopulateDimArrowSizeList(void)
{
	//will be populated with strings by builder
	wControl_p listControl = dimensionlinePLs[DIMENSION_ARROW].control;

	if (wComboBoxGetCount(listControl) == 0) {
		wComboBoxAddValue(listControl, _("Tiny"), NULL);
		wComboBoxAddValue(listControl, _("Small"), NULL);
		wComboBoxAddValue(listControl, _("Medium"), NULL);
		wComboBoxAddValue(listControl, _("Large"), NULL);
	}
}

static void InitializeBenchLists(void)
{
	//will be populated with strings by builder
	wControl_p choiceControl = benchstylePLs[BENCH_CHOICE].control;
	wControl_p orientControl = benchstylePLs[BENCH_ORIENTATION].control;

	if (wListGetCount(choiceControl) == 0) {
		BenchLoadLists(choiceControl, orientControl);
	}
}

static void UpdateBenchOrientation(void)
{
	wControl_p choiceControl = benchstylePLs[BENCH_CHOICE].control;
	wControl_p orientControl = benchstylePLs[BENCH_ORIENTATION].control;

	//will be populated with strings by builder

	BenchUpdateOrientationList(VP2L(wListGetItemContext(
	                                        choiceControl, benchChoice)),
	                           orientControl);
	wListSetIndex(orientControl, benchOrient);
}

static void ConfigureLineColor(void)
{
	switch (drawCmdContext.Op) {
	case OP_FILLCIRCLE1:
	case OP_FILLCIRCLE2:
	case OP_FILLCIRCLE3:
	case OP_FILLBOX:
	case OP_FILLPOLY:
		lineColor = fillColor;
		break;

	case OP_BENCH:
		drawCmdContext.benchOption = GetBenchData(VP2L(wListGetItemContext(
		                                     benchstylePLs[BENCH_CHOICE].control, benchChoice)), benchOrient);
		lineColor = benchColor;
		break;

	case OP_DIMLINE:
		lineColor = wDrawColorBlack;
		drawCmdContext.benchOption = dimArrowSize;
		break;

	case OP_TBLEDGE:
		lineColor = wDrawColorBlack;
		break;

	default:
		lineColor = drawLineColor;
		break;
	}
}

static STATUS_T HandleMouseEvents(wAction_t action, coOrd pos)
{
	if (drawCmdContext.Op == OP_BEZLIN) {
		wAction_t act2 = action | (bezCmdCreateLine << 8);
		return CmdBezCurve(act2, pos);
	}

	return DrawGeomMouse(action, pos, &drawCmdContext);
}

static STATUS_T HandleMouseUpEvents(wControl_p* controls, char** labels,
                                    wAction_t action,
                                    coOrd pos, BOOL_T* infoSubst)
{
	if (drawCmdContext.Op == OP_BEZLIN) {
		wAction_t act2 = action | (bezCmdCreateLine << 8);
		return CmdBezCurve(act2, pos);
	}

	drawCmdContext.show = TRUE;
	int rc = DrawGeomMouse(action, pos, &drawCmdContext);

	if (rc == C_CONTINUE && drawCmdContext.show) {
		SetupPostDrawControls(infoSubst);
	}

	return rc;
}

#define PAGE_POST_CIRCLE "circledata"
#define PAGE_POST_CURVE "curvedata"
#define PAGE_POST_LINE "linedata"
#define PAGE_POST_BOX "boxdata"
#define PAGE_POST_POLYGON "polygondata"


static void SetupPostDrawControls(BOOL_T* infoSubst)
{
	switch (drawCmdContext.Op) {
	case OP_CIRCLE1:
	case OP_CIRCLE2:
	case OP_CIRCLE3:
	case OP_FILLCIRCLE1:
	case OP_FILLCIRCLE2:
	case OP_FILLCIRCLE3:
		SetupCircleControls();
		*infoSubst = TRUE;
		break;

	case OP_CURVE1:
	case OP_CURVE2:
	case OP_CURVE3:
	case OP_CURVE4:
		SetupCurveControls();
		*infoSubst = TRUE;
		break;

	case OP_LINE:
	case OP_BENCH:
	case OP_TBLEDGE:
	case OP_POLY:
	case OP_FILLPOLY:
	case OP_POLYLINE:
		SetupLineAndPolyControls();
		*infoSubst = TRUE;
		break;

	case OP_BOX:
	case OP_FILLBOX:
		SetupBoxControls();
		*infoSubst = TRUE;
		break;

	default:
		break;
	}
}


static void SetupCircleControls()
{
	CreateDrawControls(&circledataPG);

	FormLoadControls(&circledataPG);
	InfoSetControls(mainW, PAGE_POST_CIRCLE);
}

static void SetupCurveControls()
{
	CreateDrawControls(&curvedataPG);

	FormLoadControls(&curvedataPG);
	InfoSetControls( mainW, PAGE_POST_CURVE);

}

static void SetupLineAndPolyControls()
{
	CreateDrawControls(&polygondataPG);

	FormLoadControls(&polygondataPG);
	InfoSetControls( mainW, PAGE_POST_POLYGON);
}

static void SetupBoxControls()
{
	CreateDrawControls(&boxdataPG);

	FormLoadControls(&boxdataPG);
	InfoSetControls(mainW, PAGE_POST_BOX);

}

static STATUS_T HandleSpecialCommands(wAction_t action, coOrd pos)
{
	switch (action & 0xFF) {
	case C_CANCEL:
		InfoDefaultControls();
		break;

	case C_OK:
	case C_CONFIRM:
	case C_FINISH:
		if (drawCmdContext.Op == OP_BEZLIN) {
			wAction_t act2 = (action & 0xFF) | (bezCmdCreateLine << 8);
			return CmdBezCurve(act2, pos);
		}
		return DrawGeomMouse((0x0D << 8 | wActionText), pos, &drawCmdContext);

	case C_CMDMENU:
		if (drawCmdContext.Op == OP_BEZLIN) {
			return C_CONTINUE;
		}
		break;
	default:
		LOG( log_describedraw, 1,
		     ( "unexpected action & 0xFF %d in HandleSpecialCommands\n", action & 0xFF ) )
		break;
	}

	if (drawCmdContext.Op == OP_BEZLIN) {
		wAction_t act2 = (action & 0xFF) | (bezCmdCreateLine << 8);
		return CmdBezCurve(act2, pos);
	}

	return DrawGeomMouse(action, pos, &drawCmdContext);
}

typedef struct {
	char *iconfile;
	int OP;
	char * cmdName;
	char * helpKey;
	long acclKey;
} drawData_t;

static drawData_t dlineCmds[] = {
	{ "straight-line.png", OP_LINE, N_("Draw Line"), "cmdDrawLine", ACCL_DRAWLINE},
	{ "dimension.png", OP_DIMLINE, N_("Draw Dimension Line"), "cmdDrawDimLine", ACCL_DRAWDIMLINE},
	{ "benchwork.png", OP_BENCH, N_("Draw Benchwork"), "cmdDrawBench", ACCL_DRAWBENCH},
	{ "table-edge.png", OP_TBLEDGE, N_("Draw Table Edge"), "cmdDrawTableEdge", ACCL_DRAWTBLEDGE}
};
static drawData_t dcurveCmds[] = {
	{ "curved-line-end.png", OP_CURVE1, N_("Draw Curve from End"), "cmdDrawCurveEndPt", ACCL_DRAWCURVE1},
	{ "curved-line-tangent.png", OP_CURVE2, N_("Draw Curve from Tangent"), "cmdDrawCurveTangent", ACCL_DRAWCURVE2},
	{ "curved-line-middle.png", OP_CURVE3, N_("Draw Curve from Center"), "cmdDrawCurveCenter", ACCL_DRAWCURVE3},
	{ "curved-line-chord.png", OP_CURVE4, N_("Draw Curve from Chord"), "cmdDrawCurveChord", ACCL_DRAWCURVE4},
	{ "bezier-line.png", OP_BEZLIN, N_("Draw Bezier"), "cmdDrawBezierCurve", ACCL_DRAWBEZLINE}
};
static drawData_t dcircleCmds[] = {
	{ "circle-line-center.png", OP_CIRCLE3, N_("Draw Circle from Center"), "cmdDrawCircleCenter", ACCL_DRAWCIRCLE2},
	{ "circle-line-tangent.png", OP_CIRCLE2, N_("Draw Circle from Tangent"), "cmdDrawCircleTangent", ACCL_DRAWCIRCLE3},
	{ "circle-filled-center.png", OP_FILLCIRCLE3, N_("Draw Filled Circle from Center"), "cmdDrawFilledCircleCenter", ACCL_DRAWFILLCIRCLE2},
	{ "circle-filled-tangent.png", OP_FILLCIRCLE2, N_("Draw Filled Circle from Tangent"), "cmdDrawFilledCircleTangent", ACCL_DRAWFILLCIRCLE3}
};
static drawData_t dshapeCmds[] = {
	{ "box.png", OP_BOX, N_("Draw Box"), "cmdDrawBox", ACCL_DRAWBOX},
	{ "filled-box.png", OP_FILLBOX, N_("Draw Filled Box"), "cmdDrawFilledBox", ACCL_DRAWFILLBOX},
	{ "polygon.png", OP_POLY, N_("Draw Polygon"), "cmdDrawPolygon", ACCL_DRAWPOLY},
	{ "filled-polygon.png", OP_FILLPOLY, N_("Draw Filled Polygon"), "cmdDrawFilledPolygon", ACCL_DRAWFILLPOLYGON},
	{ "polyline.png", OP_POLYLINE, N_("Draw PolyLine"), "cmdDrawPolyline", ACCL_DRAWPOLYLINE},
};

typedef struct {
	char * helpKey;
	char * menuTitle;
	char * stickyLabel;
	int cnt;
	drawData_t * data;
} drawStuff_t;

static drawStuff_t drawStuff[4] = {
	{ "cmdDrawLineSetCmd", N_("Straight Objects"), N_("Draw Straight Objects"), 4, dlineCmds },
	{ "cmdDrawCurveSetCmd", N_("Curved Lines"), N_("Draw Curved Lines"), 5, dcurveCmds },
	{ "cmdDrawCircleSetCmd", N_("Circle Lines"), N_("Draw Circles"), 4, dcircleCmds },
	{ "cmdDrawShapeSetCmd", N_("Shapes"), N_("Draw Shapes"), 5, dshapeCmds}
};


static void ChangeDraw( long changes )
{
	if ( changes & CHANGE_UNITS ) {
		wControl_p choiceControl = benchstylePLs[BENCH_CHOICE].control;
		wControl_p orientControl = benchstylePLs[BENCH_ORIENTATION].control;

		if (choiceControl && orientControl) {
			wIndex_t choice = wListGetIndex( choiceControl );
			wIndex_t orient = wListGetIndex( orientControl );
			BenchLoadLists( choiceControl, orientControl );
			wListSetIndex(choiceControl, choice );
			wListSetIndex(orientControl, orient );
		}
	}
}


/*
static void DrawDlgUpdate(
        paramGroup_p pg,
        int inx,
        void * valueP )
{
	if (inx >=6 ) {
		if (drawCmdContext.Op == OP_CIRCLE1 ||
		    drawCmdContext.Op == OP_FILLCIRCLE1 ||
		    drawCmdContext.Op == OP_CIRCLE2 ||
		    drawCmdContext.Op == OP_FILLCIRCLE2 ||
		    drawCmdContext.Op == OP_CIRCLE3 ||
		    drawCmdContext.Op == OP_FILLCIRCLE3) {
			coOrd pos = zero;
			DrawGeomMouse(C_UPDATE,pos,&drawCmdContext);
		}
		if (drawCmdContext.Op == OP_CURVE1 ||
		    drawCmdContext.Op == OP_CURVE2 ||
		    drawCmdContext.Op == OP_CURVE3 ||
		    drawCmdContext.Op == OP_CURVE4 	) {
			coOrd pos = zero;
			DrawGeomMouse(C_UPDATE,pos,&drawCmdContext);
		}
		if (drawCmdContext.Op == OP_LINE ||
		    drawCmdContext.Op == OP_BENCH||
		    drawCmdContext.Op == OP_TBLEDGE) {
			coOrd pos = zero;
			DrawGeomMouse(C_UPDATE,pos,&drawCmdContext);
		}

		if (drawCmdContext.Op == OP_BOX ||
		    drawCmdContext.Op == OP_FILLBOX	) {
			coOrd pos = zero;
			DrawGeomMouse(C_UPDATE,pos,&drawCmdContext);
		}

		if (drawCmdContext.Op == OP_POLY ||
		    drawCmdContext.Op == OP_FILLPOLY ||
		    drawCmdContext.Op == OP_POLYLINE) {
			coOrd pos = zero;
			DrawGeomMouse(C_UPDATE,pos,&drawCmdContext);
		}
		FormLoadSingleControl(&drawPG,drawAngleInx);				//Force Angle change out
		//if (pg->paramPtr[inx].enter_pressed) {
		//	coOrd pos = zero;
		//	DrawGeomMouse((0x0D<<8)|(C_TEXT&0xFF),pos,&drawCmdContext);
		//	CmdDraw(C_START,pos);
		//}
	}

	if ( inx >= 0 && pg->paramPtr[inx].valueP == &benchChoice ) {
		BenchUpdateOrientationList( VP2L(wListGetItemContext( (wList_p)
		                                 drawBenchChoicePD.control, (wIndex_t)*(long*)valueP )),
		                            (wList_p)drawBenchOrientPD.control );
	}
}
*/
EXPORT void InitCmdDraw( wMenu_p menu )
{
	int inx1, inx2;
	drawStuff_t * dsp;
	drawData_t * ddp;
	wIcon_p icon;

	lineColor = wDrawColorBlack;
	drawLineColor = wDrawColorBlack;
	fillColor = wDrawColorBlack;
	benchColor = wRGB(255,192,0);
	//FormCreateControls( &drawPG, DrawDlgUpdate );

	//FormCreateControls( &drawModPG, DrawModDlgUpdate) ;

	for ( inx1=0; inx1<4; inx1++ ) {
		dsp = &drawStuff[inx1];
		ButtonGroupBegin( _(dsp->menuTitle), dsp->helpKey, _(dsp->stickyLabel) );
		for ( inx2=0; inx2<dsp->cnt; inx2++ ) {
			ddp = &dsp->data[inx2];
			icon = CreateToolbarIconFromResource( ddp->iconfile );
			AddMenuButton( menu, CmdDraw, ddp->helpKey, _(ddp->cmdName), icon, LEVEL0_50,
			               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ddp->acclKey, I2VP(ddp->OP) );
		}
		ButtonGroupEnd();
	}

	//FormRegister( &drawPG );
	RegisterChangeNotification( ChangeDraw );

}


BOOL_T ReadTableEdge( char * line )
{
	track_p trk;
	TRKINX_T index;
	DIST_T elev0, elev1;
	trkSeg_t seg;
	wIndex_t layer;

	if ( !GetArgs( line, paramVersion<3?"dXpYpY":paramVersion<9
	               ?"dL000pYpY":"dL000pfpf",
	               &index, &layer, &seg.u.l.pos[0], &elev0, &seg.u.l.pos[1], &elev1 ) ) {
		return FALSE;
	}
	seg.type = SEG_TBLEDGE;
	seg.color = wDrawColorBlack;
	seg.lineWidth = 0;
	trk = MakeDrawFromSeg1( index, zero, 0.0, &seg );
	SetTrkLayer(trk, layer);
	return TRUE;
}

/**
 * Create a new segment for text. The data are stored in a trk structure.
 * Storage for the string is dynamically allocated.
 *
 * \param index IN of new element
 * \param pos IN coordinates of element
 * \param angle IN orientation
 * \param text IN text itself
 * \param textSize IN font size in pts
 * \param color IN text color
 * \param boxed IN outline the text
 * \param filled IN background
 * \param bg_color IN bg color
 * \return    the newly allocated trk structure
 */

EXPORT track_p NewText(
        wIndex_t index,
        coOrd pos,
        ANGLE_T angle,
        const char * text,
        CSIZE_T textSize,
        wDrawColor color,
        BOOL_T boxed,
        BOOL_T filled,
        wDrawColor bg_color)
{
	trkSeg_t tempSeg;
	track_p trk;
	tempSeg.type = SEG_TEXT;
	tempSeg.color = color;
	tempSeg.bg_color = bg_color;
	tempSeg.lineWidth = 0;
	tempSeg.u.t.pos = zero;
	tempSeg.u.t.angle = angle;
	tempSeg.u.t.fontP = NULL;
	tempSeg.u.t.fontSize = textSize;
	// MakeDrawFromSeg1() makes the object's own copy
	tempSeg.u.t.string = CAST_AWAY_CONST text;
	tempSeg.u.t.boxed = boxed;
	tempSeg.u.t.filled = filled;
	trk = MakeDrawFromSeg1( index, pos, 0.0, &tempSeg );
	return trk;
}

EXPORT BOOL_T ReadText( char * line )
{
	coOrd pos;
	// GetArgs() 'l' writes a long; CSIZE_T is an int, which a long overran
	long textSize;
	char * text;
	wIndex_t index;
	wIndex_t layer;
	track_p trk;
	ANGLE_T angle;
	wDrawColor color = wDrawColorBlack;
	wDrawColor bg_color = wDrawColorWhite;
	if ( paramVersion<3 ) {
		if (!GetArgs( line, "XXpYql", &index, &layer, &pos, &angle, &text,
		              &textSize )) {
			return FALSE;
		}
	} else if (paramVersion<9 ) {
		if (!GetArgs(line, "dL000pYql", &index, &layer, &pos, &angle, &text,
		             &textSize)) {
			return FALSE;
		}
	} else {
		if (!GetArgs(line, "dLl00pfql", &index, &layer, &color, &pos, &angle, &text,
		             &textSize )) {
			return FALSE;
		}
	}

	trk = NewText( index, pos, angle, text, (CSIZE_T)textSize, color, FALSE,
	               FALSE, bg_color );
	SetTrkLayer( trk, layer );
	MyFree(text);
	return TRUE;
}

void MenuMode(void * modeVP )
{
	int mode = (int)VP2L(modeVP);
	if ( infoSubst ) {
		InfoDefaultControls();
		infoSubst = FALSE;
	}
	if (mode == 1) {
		DrawGeomOriginMove(C_START,zero,&drawModCmdContext);
		InfoMessage("Origin Mode");
	} else  {
		DrawGeomModify(C_START,zero,&drawModCmdContext);
		InfoMessage("Points Mode");
	}
}

void MenuEnter( void * keyVP )
{
	int key = (int)VP2L(keyVP);
	int action;
	action = C_TEXT;
	action |= key<<8;
	if (drawModCmdContext.rotate_state) {
		DrawGeomOriginMove(action,zero,&drawModCmdContext);
	} else {
		DrawGeomModify(action,zero,&drawModCmdContext);
	}
}

void MenuLine( void * keyVP )
{
	int key = (int)VP2L(keyVP);
	struct extraDataDraw_t * xx = GET_EXTRA_DATA(drawModCmdContext.trk, T_DRAW,
	                              extraDataDraw_t);
	if ( drawModCmdContext.type==SEG_STRLIN || drawModCmdContext.type==SEG_CRVLIN
	     || drawModCmdContext.type==SEG_POLY ) {
		switch(key) {
		case '0':
			xx->lineType = DRAWLINESOLID;
			break;
		case '1':
			xx->lineType = DRAWLINEDASH;
			break;
		case '2':
			xx->lineType = DRAWLINEDOT;
			break;
		case '3':
			xx->lineType = DRAWLINEDASHDOT;
			break;
		case '4':
			xx->lineType = DRAWLINEDASHDOTDOT;
			break;
		case '5':
			xx->lineType = DRAWLINECENTER;
			break;
		case '6':
			xx->lineType = DRAWLINEPHANTOM;
			break;
		default:
			LOG( log_describedraw, 1, ( "unexpected key %d in MenuLine\n", key ) )
			break;
		}
		MainRedraw(); // MenuLine
	}
}

EXPORT void SetLineType( track_p trk, int width )
{
	if (QueryTrack(trk, Q_IS_DRAW)) {
		struct extraDataDraw_t * xx = GET_EXTRA_DATA(trk, T_DRAW, extraDataDraw_t);
		if ( xx->segs[0].type==SEG_STRLIN || xx->segs[0].type==SEG_CRVLIN
		     || xx->segs[0].type==SEG_POLY) {
			switch(width) {
			case 0:
				xx->lineType = DRAWLINESOLID;
				break;
			case 1:
				xx->lineType = DRAWLINEDASH;
				break;
			case 2:
				xx->lineType = DRAWLINEDOT;
				break;
			case 3:
				xx->lineType = DRAWLINEDASHDOT;
				break;
			case 4:
				xx->lineType = DRAWLINEDASHDOTDOT;
				break;
			case 5:
				xx->lineType = DRAWLINECENTER;
				break;
			case 6:
				xx->lineType = DRAWLINEPHANTOM;
				break;
			default:
				LOG( log_describedraw, 1, ( "unexpected width %d in SetLineType\n", width ) )
				break;
			}
		}
	}
}

EXPORT void InitTrkDraw( void )
{
	T_DRAW = InitObject( &drawCmds );
	AddParam( "TABLEEDGE", ReadTableEdge );
	AddParam( "TEXT", ReadText );

	log_describedraw = LogFindIndex( "describedraw" );

	drawModDelMI = MenuRegister( "Modify Draw Edit Menu" );
	drawModClose = wMenuPushCreate( drawModDelMI, "", _("Close Polygon - 'g'"), 0,
	                                MenuEnter, I2VP( 'g'));
	drawModOpen = wMenuPushCreate( drawModDelMI, "", _("Make PolyLine - 'l'"), 0,
	                               MenuEnter, I2VP( 'l'));
	drawModFill = wMenuPushCreate( drawModDelMI, "", _("Fill Polygon - 'f'"), 0,
	                               MenuEnter, I2VP( 'f'));
	drawModEmpty = wMenuPushCreate( drawModDelMI, "", _("Empty Polygon - 'u'"), 0,
	                                MenuEnter, I2VP( 'u'));
	wMenuSeparatorCreate( drawModDelMI );
	drawModPointsMode = wMenuPushCreate( drawModDelMI, "", _("Points Mode - 'p'"),
	                                     0, MenuMode, I2VP( 0 ));
	drawModDel = wMenuPushCreate( drawModDelMI, "",
	                              _("Delete Selected Point - 'Del'"), 0, MenuEnter, I2VP( 127 ));
	drawModVertex = wMenuPushCreate( drawModDelMI, "", _("Vertex Point - 'v'"), 0,
	                                 MenuEnter, I2VP( 'v' ));
	drawModRound =  wMenuPushCreate( drawModDelMI, "", _("Round Corner - 'r'"), 0,
	                                 MenuEnter, I2VP( 'r' ));
	drawModSmooth =  wMenuPushCreate( drawModDelMI, "", _("Smooth Corner - 's'"), 0,
	                                  MenuEnter, I2VP( 's' ));
	wMenuSeparatorCreate( drawModDelMI );
	drawModLinMI = wMenuMenuCreate( drawModDelMI, "", _("LineType...") );
	drawModSolid =  wMenuPushCreate( drawModLinMI, "", _("Solid Line"), 0, MenuLine,
	                                 I2VP( '0' ));
	drawModDot =  wMenuPushCreate( drawModLinMI, "", _("Dashed Line"), 0, MenuLine,
	                               I2VP( '1' ));
	drawModDash =  wMenuPushCreate( drawModLinMI, "", _("Dotted Line"), 0, MenuLine,
	                                I2VP( '2' ));
	drawModDashDot =  wMenuPushCreate( drawModLinMI, "", _("Dash-Dot Line"), 0,
	                                   MenuLine, I2VP( '3' ));
	drawModDashDotDot =  wMenuPushCreate( drawModLinMI, "", _("Dash-Dot-Dot Line"),
	                                      0, MenuLine, I2VP( '4' ));
	drawModCenterDot =  wMenuPushCreate( drawModLinMI, "", _("Center-Dot Line"), 0,
	                                     MenuLine, I2VP( '5' ));
	drawModPhantom =  wMenuPushCreate( drawModLinMI, "", _("Phantom-Dot Line"), 0,
	                                   MenuLine, I2VP( '6' ));
	wMenuSeparatorCreate( drawModDelMI );
	drawModriginMode = wMenuPushCreate( drawModDelMI, "", _("Origin Mode - 'o'"), 0,
	                                    MenuMode, I2VP( 1 ));
	drawModOrigin = wMenuPushCreate( drawModDelMI, "", _("Reset Origin - '0'"), 0,
	                                 MenuEnter, I2VP( '0' ));
	drawModLast = wMenuPushCreate( drawModDelMI, "", _("Origin to Selected - 'l'"),
	                               0, MenuEnter, I2VP( 'l' ));
	drawModCenter = wMenuPushCreate( drawModDelMI, "", _("Origin to Middle - 'm'"),
	                                 0, MenuEnter, I2VP( 'm'));

}
