/*
 * $Header: /home/dmarkle/xtrkcad-fork-cvs/xtrkcad/app/bin/trkseg.c,v 1.2 2006-05-30 16:11:55 m_fischer Exp $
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
#include "fileio.h"
#include "form.h"
#include "track.h"
#include "trkendpt.h"
#include "misc.h"
#include "cbezier.h"
#include "tbezier.h"
#include "cjoin.h"
#include "include/utf8convert.h"

// working segments
dynArr_t tempSegs_da;

static int log_trkseg = -1;

// U5 - custom info line - reordedd values
BOOL_T customLineReorder;

/*****************************************************************************
 *
 * TRACK SEGMENTS
 *
 * Notes: Segments are used
 * 1. as temporary elements during editing operations
 * 2. as a means of grouping primitives for compounds
 * 3. as the way of drawing and operating on Bezier curves
 *
 * They are stored as dynamic arrays which can be displayed and operated on as sets.
 *
 */


/*
 * Build a Segment that has a radius and passes through two points. This uses the knowledge
 * that the center of curve is always on an orthogonal line through the bisection of a chord.
 */
EXPORT void ComputeCurvedSeg(
        trkSeg_p s,
        DIST_T radius,
        coOrd p0,
        coOrd p1 )
{
	DIST_T d;
	ANGLE_T a, aa, aaa;
	s->u.c.radius = radius;
	d = FindDistance( p0, p1 )/2.0;
	a = FindAngle( p0, p1 );
	if (radius > 0) {
		aa = R2D(asin( d/radius ));
		aaa = a + (90.0 - aa);
		Translate( &s->u.c.center, p0, aaa, radius );
		s->u.c.a0 = NormalizeAngle( aaa + 180.0 );
		s->u.c.a1 = aa*2.0;
	} else {
		aa = R2D(asin( d/(-radius) ));
		aaa = a - (90.0 - aa);
		Translate( &s->u.c.center, p0, aaa, -radius );
		s->u.c.a0 = NormalizeAngle( aaa + 180.0 - aa *2.0 );
		s->u.c.a1 = aa*2.0;
	}
}


EXPORT coOrd GetSegEndPt(
        trkSeg_p segPtr,
        EPINX_T ep,
        BOOL_T bounds,
        ANGLE_T * angleR )
{
	coOrd pos = zero;
	ANGLE_T angle, a, a0, a1 = 0.0;
	DIST_T r;

	switch (segPtr->type) {
	case SEG_STRTRK:
	case SEG_STRLIN:
	case SEG_DIMLIN:
	case SEG_BENCH:
	case SEG_TBLEDGE:
		pos = segPtr->u.l.pos[ep];
		angle = FindAngle( segPtr->u.l.pos[1-ep], segPtr->u.l.pos[ep] );
		break;
	case SEG_CRVLIN:
	case SEG_CRVTRK:
		a0 = segPtr->u.c.a0;
		a1 = segPtr->u.c.a1;
		r = fabs( segPtr->u.c.radius );
		a = a0;
		if ( (ep==1) == (segPtr->u.c.radius>0) ) {
			a += a1;
			angle = NormalizeAngle( a+90 );
		} else {
			angle = NormalizeAngle( a-90 );
		}
		if (bounds) {
			POS_T x0 = r * sin(D2R(a0));
			POS_T x1 = r * sin(D2R(a0+a1));
			POS_T y0 = r * cos(D2R(a0));
			POS_T y1 = r * cos(D2R(a0+a1));
			if (ep == 0) {
				pos.x = segPtr->u.c.center.x + (((a0<=270.0)&&(a0+a1>=270.0)) ?
				                                (-r) : min(x0,x1));
				pos.y = segPtr->u.c.center.y + (((a0<=180.0)&&(a0+a1>=180.0)) ?
				                                (-r) : min(y0,y1));
			} else {
				pos.x = segPtr->u.c.center.x + (((a0<= 90.0)&&(a0+a1>= 90.0)) ?
				                                (r) : max(x0,x1));
				pos.y = segPtr->u.c.center.y + ((a0+a1>=360.0) ?
				                                (r) : max(y0,y1));
			}
		} else {
			PointOnCircle( &pos, segPtr->u.c.center, fabs(segPtr->u.c.radius), a );
		}
		break;
	case SEG_JNTTRK:
		pos = GetJointSegEndPos( segPtr->u.j.pos, segPtr->u.j.angle, segPtr->u.j.l0,
		                         segPtr->u.j.l1, segPtr->u.j.R, segPtr->u.j.L, segPtr->u.j.negate,
		                         segPtr->u.j.flip, segPtr->u.j.Scurve, ep, &angle );
		break;
	case SEG_BEZTRK:
	case SEG_BEZLIN:
		if (ep ==1) {
			pos = segPtr->u.b.pos[3];       //For Bezier, use the End Points of the overall curve
			angle = FindAngle(segPtr->u.b.pos[2],segPtr->u.b.pos[3]);
		} else {
			pos = segPtr->u.b.pos[0];
			angle = FindAngle(segPtr->u.b.pos[1],segPtr->u.b.pos[0]);
		}

		break;
	default:
		CHECKMSG( FALSE, ("GetSegCntPt(%c)", segPtr->type ) );
	}
	if ( angleR ) {
		*angleR = angle;
	}
	return pos;
}

/**
 * Calculate the bounding box for a string.
 *
 * \param pos IN position of text
 * \param angle IN text angle
 * \param str IN the string
 * \param fs IN size of font
 * \param loR OUT bottom left corner
 * \param hiR OUT top right corner
 */
EXPORT void GetTextBounds(
        coOrd pos,
        ANGLE_T angle,
        char * str,
        FONTSIZE_T fs,
        coOrd * loR,
        coOrd * hiR )
{

	coOrd size, size2;
	POS_T descent = 0.0, ascent = 0.0;
	coOrd lo, hi;
	coOrd p[4];
	coOrd lastL;
	int i;

	DrawMultiLineTextSize(&mainD, str, NULL, fs, FALSE, &size, &lastL);
	// set up the corners of the rectangle
	p[0].x = p[3].x = 0.0;
	p[1].x = p[2].x = size.x;
	DrawTextSize2(&mainD, "A", NULL, fs, FALSE, &size2, &descent, &ascent);
	p[0].y = p[1].y = lastL.y - descent;
	p[2].y = p[3].y = size2.y;

	lo = hi = zero;

	// rotate each point
	for (i=0; i<4; i++) {
		Rotate(&p[i], zero, angle);

		if (p[i].x < lo.x) {
			lo.x = p[i].x;
		}

		if (p[i].y < lo.y) {
			lo.y = p[i].y;
		}

		if (p[i].x > hi.x) {
			hi.x = p[i].x;
		}

		if (p[i].y > hi.y) {
			hi.y = p[i].y;
		}
	}

	// now recaclulate the corners
	loR->x = pos.x + lo.x;
	loR->y = pos.y + lo.y;
	hiR->x = pos.x + hi.x;
	hiR->y = pos.y + hi.y;
}


static void Get1SegBounds( trkSeg_p segPtr, coOrd xlat, ANGLE_T angle,
                           coOrd *lo, coOrd *hi )
{
	int inx;
	coOrd p0, p1, pBez;
	coOrd width;
	LWIDTH_T lwidth;

	width = zero;
	if (segPtr->lineWidth < 0) {
		// TO DO: Using scale is correct, but the correct context may not be mainD
		// For now, we're assuming it will be close enough to zero
		lwidth = 0; // -(DIST_T)segPtr->lineWidth / mainD.scale;
	} else {
		lwidth = (LWIDTH_T)segPtr->lineWidth;
	}

	switch ( segPtr->type ) {
	case ' ':
		return;
	case SEG_STRTRK:
	case SEG_CRVTRK:
	case SEG_STRLIN:
	case SEG_DIMLIN:
	case SEG_BENCH:
	case SEG_TBLEDGE:
	case SEG_CRVLIN:
	case SEG_JNTTRK:
		REORIGIN( p0, GetSegEndPt( segPtr, 0, FALSE, NULL ), angle, xlat )
		REORIGIN( p1, GetSegEndPt( segPtr, 1, FALSE, NULL ), angle, xlat )
		if (p0.x < p1.x) {
			lo->x = p0.x;
			hi->x = p1.x;
		} else {
			lo->x = p1.x;
			hi->x = p0.x;
		}
		if (p0.y < p1.y) {
			lo->y = p0.y;
			hi->y = p1.y;
		} else {
			lo->y = p1.y;
			hi->y = p0.y;
		}
		if ( (segPtr->type == SEG_CRVTRK) ||
		     (segPtr->type == SEG_CRVLIN) ) {
			/* TODO: be more precise about curved line width */
			width.x = width.y = lwidth;
			coOrd pc;
			REORIGIN( pc, segPtr->u.c.center, angle, xlat );
			ANGLE_T a0 = NormalizeAngle( segPtr->u.c.a0 + angle );
			ANGLE_T a1 = segPtr->u.c.a1;
			DIST_T radius = fabs(segPtr->u.c.radius);
			if ( a1 >= 360.0 ) {
				lo->x = pc.x - radius;
				lo->y = pc.y - radius;
				hi->x = pc.x + radius;
				hi->y = pc.y + radius;
				break;
			}

			if ( a0 + a1 >= 360.0  ) {
				hi->y = pc.y + radius;
			}
			if ( a0 < 90.0 && a0+a1 >= 90.0 ) {
				hi->x = pc.x + radius;
			}
			if ( a0 > 90.0 && a0+a1 >= 450.0 ) {
				hi->x = pc.x + radius;
			}
			if ( a0 < 180.0 && a0+a1 >= 180.0 ) {
				lo->y = pc.y - radius;
			}
			if (a0 > 180.0 && a0+a1 >= 540.0 ) {
				lo->y = pc.y - radius;
			}
			if ( a0 < 270.0 && a0+a1 >= 270.0 ) {
				lo->x = pc.x - radius;
			}
			if ( a0 > 270.0 && a0+a1 >= 630.0 ) {
				lo->x = pc.x - radius;
			}
		}
		if ( segPtr->type == SEG_STRLIN ) {
			width.x = lwidth * fabs(cos(D2R(FindAngle(p0, p1))));
			width.y = lwidth * fabs(sin(D2R(FindAngle(p0, p1))));
		} else if ( segPtr->type == SEG_BENCH ) {
			width.x = BenchGetWidth( segPtr->u.l.option ) * fabs(cos( D2R( FindAngle(p0,
			          p1) ) ) ) / 2.0;
			width.y = BenchGetWidth( segPtr->u.l.option ) * fabs(sin( D2R( FindAngle(p0,
			          p1) ) ) ) / 2.0;
		}
		break;
	case SEG_POLY:
		/* TODO: be more precise about poly line width */
		width.x = width.y = lwidth;
		__attribute__((fallthrough));
	case SEG_FILPOLY:
		for (inx=0; inx<segPtr->u.p.cnt; inx++ ) {
			REORIGIN( p0, segPtr->u.p.pts[inx].pt, angle, xlat )
			if (inx==0) {
				*lo = *hi = p0;
			} else {
				if (p0.x < lo->x) {
					lo->x = p0.x;
				}
				if (p0.y < lo->y) {
					lo->y = p0.y;
				}
				if (p0.x > hi->x) {
					hi->x = p0.x;
				}
				if (p0.y > hi->y) {
					hi->y = p0.y;
				}
			}
		}
		break;
	case SEG_FILCRCL:
		REORIGIN( p0, segPtr->u.c.center, angle, xlat )
		lo->x = p0.x - fabs(segPtr->u.c.radius);
		hi->x = p0.x + fabs(segPtr->u.c.radius);
		lo->y = p0.y - fabs(segPtr->u.c.radius);
		hi->y = p0.y + fabs(segPtr->u.c.radius);
		break;
	case SEG_TEXT:
		REORIGIN( p0, segPtr->u.t.pos, angle, xlat )
		GetTextBounds( p0, angle+segPtr->u.t.angle, segPtr->u.t.string,
		               segPtr->u.t.fontSize, lo, hi );
		break;
	/* The following code is executed only for Cornu track */
	case SEG_BEZLIN:
	case SEG_BEZTRK:								//Bezier control arms form a "tent" around the curve
		REORIGIN( pBez, segPtr->u.b.pos[0], angle, xlat )
		lo->x = hi->x = pBez.x;
		lo->y = hi->y = pBez.y;
		for (int i=1; i<4; i++) {
			REORIGIN(pBez, segPtr->u.b.pos[i], angle, xlat)
			lo->x = lo->x>pBez.x?pBez.x:lo->x;
			lo->y = lo->y>pBez.y?pBez.y:lo->y;
			hi->x = hi->x<pBez.x?pBez.x:hi->x;
			hi->y = hi->y<pBez.y?pBez.y:hi->y;
		}
		width.x = width.y = lwidth;
		break;
	default:
		;
	}
	lo->x -= width.x;
	lo->y -= width.y;
	hi->x += width.x;
	hi->y += width.y;
}


EXPORT void GetSegBounds(
        coOrd xlat,
        ANGLE_T angle,
        wIndex_t segCnt,
        trkSeg_p segs,
        coOrd * orig_ret,
        coOrd * size_ret )
{
	trkSeg_p s;
	coOrd lo, hi, tmpLo, tmpHi;
	BOOL_T first;

	first = TRUE;
	for (s=segs; s<&segs[segCnt]; s++) {
		if (s->type == ' ') {
			continue;
		}

		if (first) {
			Get1SegBounds( s, xlat, angle, &lo, &hi );
			first = FALSE;
		} else {
			Get1SegBounds( s, xlat, angle, &tmpLo, &tmpHi );
			if (tmpLo.x < lo.x) {
				lo.x = tmpLo.x;
			}
			if (tmpLo.y < lo.y) {
				lo.y = tmpLo.y;
			}
			if (tmpHi.x > hi.x) {
				hi.x = tmpHi.x;
			}
			if (tmpHi.y > hi.y) {
				hi.y = tmpHi.y;
			}
		}
	}
	if (first) {
		*orig_ret = xlat;
		*size_ret = zero;
		return;
	}
	if (lo.x < hi.x) {
		orig_ret->x = lo.x;
		size_ret->x = hi.x-lo.x;
	} else {
		orig_ret->x = hi.x;
		size_ret->x = lo.x-hi.x;
	}
	if (lo.y < hi.y) {
		orig_ret->y = lo.y;
		size_ret->y = hi.y-lo.y;
	} else {
		orig_ret->y = hi.y;
		size_ret->y = lo.y-hi.y;
	}
}


EXPORT void MoveSegs(
        wIndex_t segCnt,
        trkSeg_p segs,
        coOrd orig )
{
	trkSeg_p s;
	int inx;

	for (s=segs; s<&segs[segCnt]; s++) {
		switch (s->type) {
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
		case SEG_STRTRK:
			s->u.l.pos[0].x += orig.x;
			s->u.l.pos[0].y += orig.y;
			s->u.l.pos[1].x += orig.x;
			s->u.l.pos[1].y += orig.y;
			break;
		case SEG_CRVLIN:
		case SEG_CRVTRK:
		case SEG_FILCRCL:
			s->u.c.center.x += orig.x;
			s->u.c.center.y += orig.y;
			break;
		case SEG_TEXT:
			s->u.t.pos.x += orig.x;
			s->u.t.pos.y += orig.y;
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			for (inx=0; inx<s->u.p.cnt; inx++) {
				s->u.p.pts[inx].pt.x += orig.x;
				s->u.p.pts[inx].pt.y += orig.y;
			}
			break;
		case SEG_JNTTRK:
			s->u.j.pos.x += orig.x;
			s->u.j.pos.y += orig.y;
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			for (inx=0; inx<4; inx++) {
				s->u.b.pos[inx].x +=orig.x;
				s->u.b.pos[inx].y +=orig.y;
			}
			FixUpBezierSeg(s->u.b.pos,s,s->type == SEG_BEZTRK);
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in MoveSegs\n", s->type ) )
			break;
		}
	}
}


EXPORT void RotateSegs(
        wIndex_t segCnt,
        trkSeg_p segs,
        coOrd orig,
        ANGLE_T angle )
{
	trkSeg_p s;
	int inx;

	for (s=segs; s<&segs[segCnt]; s++) {
		switch (s->type) {
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
		case SEG_STRTRK:
			Rotate( &s->u.l.pos[0], orig, angle );
			Rotate( &s->u.l.pos[1], orig, angle );
			break;
		case SEG_CRVLIN:
		case SEG_CRVTRK:
		case SEG_FILCRCL:
			Rotate( &s->u.c.center, orig, angle );
			s->u.c.a0 = NormalizeAngle( s->u.c.a0+angle );
			break;
		case SEG_TEXT:
			Rotate( &s->u.t.pos, orig, angle );
			s->u.t.angle = NormalizeAngle( s->u.t.angle+angle );
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			for (inx=0; inx<s->u.p.cnt; inx++) {
				Rotate( &s->u.p.pts[inx].pt, orig, angle );
			}
			break;
		case SEG_JNTTRK:
			Rotate( &s->u.j.pos, orig, angle );
			s->u.j.angle = NormalizeAngle( s->u.j.angle+angle );
			break;
		case SEG_BEZLIN:
		case SEG_BEZTRK:
			Rotate( &s->u.b.pos[0], orig, angle );
			Rotate( &s->u.b.pos[1], orig, angle );
			Rotate( &s->u.b.pos[2], orig, angle );
			Rotate( &s->u.b.pos[3], orig, angle );
			FixUpBezierSeg(s->u.b.pos,s,s->type == SEG_BEZTRK);
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in RotateSegs\n", s->type ) )
			break;
		}
	}
}

EXPORT void FlipSegs(
        wIndex_t segCnt,
        trkSeg_p segs,
        coOrd orig,
        ANGLE_T angle )
{
	trkSeg_p s;
	int inx;

	for (s=segs; s<&segs[segCnt]; s++) {
		switch (s->type) {
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
		case SEG_STRTRK:
			s->u.l.pos[0].y = -s->u.l.pos[0].y;
			s->u.l.pos[1].y = -s->u.l.pos[1].y;
			break;
		case SEG_CRVTRK:
			s->u.c.radius = - s->u.c.radius;
			__attribute__((fallthrough));
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			s->u.c.center.y = -s->u.c.center.y;
			if ( s->u.c.a1 < 360.0 ) {
				s->u.c.a0 = NormalizeAngle( 180.0 - s->u.c.a0 - s->u.c.a1 );
			}
			break;
		case SEG_TEXT:
			s->u.t.pos.y = -s->u.t.pos.y;
			/* TODO flip text angle */
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			// In place: the caller owns the points. An Undo snapshot has
			// its own copy (StoreCompound(), StoreDraw()), and Refresh
			// clones a definition's points first (Development Issues #110)
			for (inx=0; inx<s->u.p.cnt; inx++) {
				s->u.p.pts[inx].pt.y = -s->u.p.pts[inx].pt.y;
			}
			break;
		case SEG_JNTTRK:
			s->u.j.pos.y = - s->u.j.pos.y;
			s->u.j.angle = NormalizeAngle( 180.0 - s->u.j.angle );
			s->u.j.negate = ! s->u.j.negate;
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			s->u.b.pos[0].y = -s->u.b.pos[0].y;
			s->u.b.pos[1].y = -s->u.b.pos[1].y;
			s->u.b.pos[2].y = -s->u.b.pos[2].y;
			s->u.b.pos[3].y = -s->u.b.pos[3].y;
			FixUpBezierSeg(s->u.b.pos,s,s->type == SEG_BEZTRK);
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in FlipSegs\n", s->type ) )
			break;
		}
	}
}


EXPORT void RescaleSegs(
        wIndex_t segCnt,
        trkSeg_p segs,
        DIST_T scale_x,
        DIST_T scale_y,
        DIST_T scale_w )
{
	trkSeg_p s;
	int inx;

	for (s=segs; s<&segs[segCnt]; s++) {
		if (s->lineWidth>0) {
			s->lineWidth *= scale_w;
		}
		switch (s->type) {
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
		case SEG_STRTRK:
			s->u.l.pos[0].y *= scale_y;
			s->u.l.pos[0].x *= scale_x;
			s->u.l.pos[1].x *= scale_x;
			s->u.l.pos[1].y *= scale_y;
			break;
		case SEG_CRVTRK:
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			s->u.c.center.x *= scale_x;
			s->u.c.center.y *= scale_y;
			s->u.c.radius *= scale_w;
			break;
		case SEG_TEXT:
			s->u.t.pos.x *= scale_x;
			s->u.t.pos.y *= scale_y;
			s->u.t.fontSize *= scale_w;
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			for (inx=0; inx<s->u.p.cnt; inx++) {
				s->u.p.pts[inx].pt.x *= scale_x;
				s->u.p.pts[inx].pt.y *= scale_y;
			}
			break;
		case SEG_JNTTRK:
			s->u.j.pos.x *= scale_x;
			s->u.j.pos.y *= scale_y;
			s->u.j.R *= scale_w;
			s->u.j.L *= scale_w;
			s->u.j.l0 *= scale_w;
			s->u.j.l1 *= scale_w;
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			s->u.b.pos[0].y *= scale_y;
			s->u.b.pos[0].x *= scale_x;
			s->u.b.pos[1].x *= scale_x;
			s->u.b.pos[1].y *= scale_y;
			s->u.b.pos[2].y *= scale_y;
			s->u.b.pos[2].x *= scale_x;
			s->u.b.pos[3].x *= scale_x;
			s->u.b.pos[3].y *= scale_y;
			FixUpBezierSeg(s->u.b.pos,s,s->type == SEG_BEZTRK);

			break;

		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in RescaleSegs\n", s->type ) )
			break;
		}
	}
}


EXPORT void CloneFilledDraw(
        int segCnt,
        trkSeg_p segs,
        BOOL_T reorigin )
{
	pts_t * newPts;
	trkSeg_p sp;
	wIndex_t inx;

	for ( sp=segs; sp<&segs[segCnt]; sp++ ) {
		switch (sp->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			newPts = (pts_t*)MyMalloc( sp->u.p.cnt * sizeof (pts_t) );
			memcpy( newPts, sp->u.p.pts, sp->u.p.cnt * sizeof (pts_t) );
			if ( reorigin ) {
				for ( inx = 0; inx<sp->u.p.cnt; inx++ ) {
					REORIGIN( newPts[inx].pt, sp->u.p.pts[inx].pt, sp->u.p.angle, sp->u.p.orig );
				}
				sp->u.p.angle = 0;
				sp->u.p.orig = zero;
			}
			//if (sp->u.p.pts)    Can't do this a pts could be pointing at static
			//	free(sp->u.p.pts);
			sp->u.p.pts = newPts;
			break;
		case SEG_TEXT:
			sp->u.t.string = MyStrdup( sp->u.t.string);
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			// NOTE Don't free storage See CS:036e709b4ca9
			DYNARR_INIT( trkSeg_t, sp->bezSegs );
			FixUpBezierSeg(sp->u.b.pos,sp,sp->type == SEG_BEZTRK);
			break;
		default:
			break;
		}
	}
}


/**
 * Free what an array of segments owns, by segment type: the points of a
 * polygon, the string of a text and the arcs of a Bezier segment. The
 * counterpart of CloneFilledDraw(). Only for an array that owns all of it,
 * not for a byte copy that still shares it (Development Issues #131).
 *
 * \param segCnt IN number of segments
 * \param segs IN OUT the segments; the array itself is not freed
 */
EXPORT void FreeFilledDraw(
        int segCnt,
        trkSeg_p segs )
{
	trkSeg_p sp;

	// An empty array may have no storage yet
	if ( segs == NULL ) {
		return;
	}
	for ( sp=segs; sp<&segs[segCnt]; sp++ ) {
		switch (sp->type) {
		case SEG_POLY:
		case SEG_FILPOLY:
			if ( sp->u.p.pts ) {
				MyFree( sp->u.p.pts );
			}
			sp->u.p.pts = NULL;
			break;
		case SEG_TEXT:
			if (sp->u.t.string) {
				MyFree(sp->u.t.string);
			}
			sp->u.t.string = NULL;
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			DYNARR_FREE( trkSeg_t, sp->bezSegs );
			break;
		default:
			break;
		}
	}
}

/*
 * DistanceSegs
 *
 * Find the closest point on the Segs to the point pos.
 * Return the distance to the point, the point on the curve and the index of the segment that contains it.
 *
 */

EXPORT DIST_T DistanceSegs(
        coOrd orig,
        ANGLE_T angle,
        wIndex_t segCnt,
        trkSeg_p segPtr,
        coOrd * pos,
        wIndex_t * inx_ret )
{
	DIST_T d, dd = DIST_INF, ddd;
	coOrd p0, p1, p2, pt, lo, hi;
	BOOL_T found = FALSE;
	wIndex_t inx, lin;
	segProcData_t segProcData2;
	p0 = *pos;
	Rotate( &p0, orig, -angle );
	p0.x -= orig.x;
	p0.y -= orig.y;
	d = dd;
	for ( inx=0; segCnt>0; segPtr++,segCnt--,inx++) {
		p1 = p0;
		switch (segPtr->type) {
		case SEG_STRTRK:
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			dd = LineDistance( &p1, segPtr->u.l.pos[0], segPtr->u.l.pos[1] );
			if ( segPtr->type == SEG_BENCH ) {
				if ( dd < BenchGetWidth( segPtr->u.l.option )/2.0 ) {
					dd = 0.0;
				}
			}
			break;
		case SEG_CRVTRK:
		case SEG_CRVLIN:
		case SEG_FILCRCL:
			dd = CircleDistance( &p1, segPtr->u.c.center, fabs(segPtr->u.c.radius),
			                     segPtr->u.c.a0, segPtr->u.c.a1 );
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			ddd = DIST_INF;
			for (lin=0; lin<segPtr->u.p.cnt; lin++) {
				pt = p0;
				if (lin < segPtr->u.p.cnt-1 ) {
					ddd = LineDistance( &pt, segPtr->u.p.pts[lin].pt, segPtr->u.p.pts[lin+1].pt );
				} else if (segPtr->u.p.polyType != POLYLINE) {
					ddd = LineDistance( &pt, segPtr->u.p.pts[lin].pt, segPtr->u.p.pts[0].pt );
				}
				if ( ddd < dd ) {
					dd = ddd;
					p1 = pt;
				}
			}
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			dd = DIST_INF;
			pt = p0;
			for (int i = 0; i<segPtr->bezSegs.cnt; i++) {
				segProcData2.distance.pos1 = pt;
				SegProc(SEGPROC_DISTANCE,&DYNARR_N(trkSeg_t,segPtr->bezSegs,i),&segProcData2);
				if (segProcData2.distance.dd<dd) {
					dd = segProcData2.distance.dd;
					p1 = segProcData2.distance.pos1;
				}
			}
			break;
		case SEG_TEXT:
			/*GetTextBounds( segPtr->u.t.pos, angle+segPtr->u.t.angle, segPtr->u.t.string, segPtr->u.t.fontSize, &lo, &hi );*/
			GetTextBounds( zero, 0, segPtr->u.t.string, segPtr->u.t.fontSize, &lo,
			               &hi ); //lo and hi are relative to seg origin
			p1.x -= segPtr->u.t.pos.x;
			p1.y -= segPtr->u.t.pos.y;
			Rotate( &p1, zero, -segPtr->u.t.angle );
			if (p1.x > lo.x && p1.x < hi.x && p1.y >lo.y
			    && p1.y < hi.y) {  //Within rectangle - therefore small dist
				hi.x /= 2.0;
				hi.y /= 2.0;
				dd = 0.1*FindDistance(hi, p1)/FindDistance(lo,
				        hi);  // Proportion to mean that the closer we to the center or the smaller the target in overlapping cases, the more likely we pick it
				break;
			}
			hi.x /= 2.0;   // rough center of rectangle
			hi.y /= 2.0;
			if (fabs((p1.x-hi.x)/hi.x)<fabs((p1.y
			                                 -hi.y)/hi.y)) {  	// Proportionally closer to x
				if (p1.x > hi.x) { dd = (p1.x - hi.x); }
				else { dd = fabs(p1.x-hi.x); }
			} else {												// Closer to y
				if (p1.y > hi.y) { dd = (p1.y - hi.y); }
				else { dd = fabs(p1.y-hi.y); }
			}
			/*printf( "dx=%0.4f dy=%0.4f dd=%0.3f\n", dx, dy, dd );*/
			/*
						if ( p1.x >= lo.x && p1.x <= hi.x &&
							 p1.y >= lo.y && p1.y <= hi.y ) {
							p1.x = (lo.x+hi.x)/2.0;
							p1.y = (lo.y+hi.y)/2.0;
							dd = FindDistance( p1, p1 );
						}
			*/
			break;
		case SEG_JNTTRK:
			dd = JointDistance( &p1, segPtr->u.j.pos, segPtr->u.j.angle, segPtr->u.j.l0,
			                    segPtr->u.j.l1, segPtr->u.j.R, segPtr->u.j.L, segPtr->u.j.negate,
			                    segPtr->u.j.Scurve );
			break;
		default:
			dd = DIST_INF;
		}
		if (dd < d) {
			d = dd;
			p2 = p1;
			if (inx_ret) {
				*inx_ret = inx;
			}
			found = TRUE;
		}
	}
	if (found) {
		p2.x += orig.x;
		p2.y += orig.y;
		Rotate( &p2, orig, angle );
		*pos = p2;
	}
	return d;
}

/*
 * Get the angle at a point on the segments closest to pos1
 * Optionally return the index of the segment and the distance to that point
 *
 */
EXPORT ANGLE_T GetAngleSegs(
        wIndex_t segCnt,
        trkSeg_p segPtr,
        coOrd * pos1,						// Now IN/OUT OUT =
        wIndex_t * segInxR,
        DIST_T * dist,
        BOOL_T * seg_backwards,
        wIndex_t * subSegInxR,
        BOOL_T * negative_radius)
{
	wIndex_t inx;
	ANGLE_T angle = 0.0;
	coOrd p0,p1;
	DIST_T d, dd;
	segProcData_t segProcData;
	coOrd pos2 = * pos1;
	BOOL_T negative = FALSE;
	BOOL_T backwards = FALSE;
	if (subSegInxR) { *subSegInxR = -1; }

	d = DistanceSegs( zero, 0.0, segCnt, segPtr, &pos2, &inx ); //
	if (dist) { * dist = d; }
	segPtr += inx;
	segProcData.getAngle.pos = pos2;
	switch ( segPtr->type ) {
	case SEG_STRTRK:
	case SEG_STRLIN:
	case SEG_DIMLIN:
	case SEG_BENCH:
	case SEG_TBLEDGE:
		StraightSegProc( SEGPROC_GETANGLE, segPtr, &segProcData );
		angle = segProcData.getAngle.angle;
		break;
	case SEG_CRVTRK:
	case SEG_CRVLIN:
	case SEG_FILCRCL:
		CurveSegProc( SEGPROC_GETANGLE, segPtr, &segProcData );
		angle = segProcData.getAngle.angle;
		negative = segProcData.getAngle.negative_radius;
		backwards = segProcData.getAngle.backwards;
		break;
	case SEG_JNTTRK:
		JointSegProc( SEGPROC_GETANGLE, segPtr, &segProcData );
		angle = segProcData.getAngle.angle;
		break;
	case SEG_BEZTRK:
	case SEG_BEZLIN:
		BezierSegProc( SEGPROC_GETANGLE, segPtr, &segProcData );
		angle = segProcData.getAngle.angle;
		negative = segProcData.getAngle.negative_radius;
		backwards = segProcData.getAngle.backwards;
		if (subSegInxR) { *subSegInxR = segProcData.getAngle.bezSegInx; }
		break;
	case SEG_POLY:
	case SEG_FILPOLY:
		p0 = p1 = pos2;
		dd = LineDistance( &p0, segPtr->u.p.pts[segPtr->u.p.cnt-1].pt,
		                   segPtr->u.p.pts[0].pt );
		angle = FindAngle( segPtr->u.p.pts[segPtr->u.p.cnt-1].pt,
		                   segPtr->u.p.pts[0].pt );
		for ( inx=0; inx<segPtr->u.p.cnt-1; inx++ ) {
			p0 = p1;
			d = LineDistance( &p0, segPtr->u.p.pts[inx].pt, segPtr->u.p.pts[inx+1].pt );
			if ( d < dd ) {
				dd = d;
				angle = FindAngle( segPtr->u.p.pts[inx].pt, segPtr->u.p.pts[inx+1].pt );
				if (subSegInxR) { *subSegInxR = inx; }
				pos2 = p0;
			}
		}
		break;
	case SEG_TEXT:
		angle = segPtr->u.t.angle;
		break;
	default:
		CHECKMSG( FALSE, ( "GetAngleSegs(%d)", segPtr->type ) );
	}
	if ( segInxR ) { *segInxR = inx; }
	if (seg_backwards) { *seg_backwards = backwards; }
	if (negative_radius) { *negative_radius = negative; }

	* pos1 = pos2;
	return angle;
}

/****************************************************************************
 *
 * Color
 *
 ****************************************************************************/

typedef struct {
	FLOAT_T h, s, v;
} hsv_t;
static FLOAT_T max_s;
static FLOAT_T max_v;
static dynArr_t hsv_da;
#define hsv(N) DYNARR_N( hsv_t, hsv_da, N )

static void Hsv2rgb(
        hsv_t	hsv,
        long	*rgb )
{
	FLOAT_T r=0, g=0, b=0;

	if (hsv.s == 0.0) {
		hsv.s = 0.000001;
	}

	if (hsv.h == -1.0) {
		r = hsv.v;
		g = hsv.v;
		b = hsv.v;
	} else {
		if (hsv.h == 360.0) {
			hsv.h = 0.0;
		}
		hsv.h = hsv.h / 60.0;
		int i = (int) hsv.h;
		FLOAT_T f = hsv.h - i;
		FLOAT_T w = hsv.v * (1.0 - hsv.s);
		FLOAT_T q = hsv.v * (1.0 - (hsv.s * f));
		FLOAT_T t = hsv.v * (1.0 - (hsv.s * (1.0 - f)));

		switch (i) {
		case 0:
			r = hsv.v;
			g = t;
			b = w;
			break;
		case 1:
			r = q;
			g = hsv.v;
			b = w;
			break;
		case 2:
			r = w;
			g = hsv.v;
			b = t;
			break;
		case 3:
			r = w;
			g = q;
			b = hsv.v;
			break;
		case 4:
			r = t;
			g = w;
			b = hsv.v;
			break;
		case 5:
			r = hsv.v;
			g = w;
			b = q;
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected hue sector %d in Hsv2rgb\n", i ) )
			break;
		}
	}
	*rgb = wRGB( (int)(r*255), (int)(g*255), (int)(b*255) );
}


static void Rgb2hsv(
        long	 rgb,
        hsv_t	*hsv )
{
	FLOAT_T r, g, b;
	FLOAT_T rgbMax, rgbMin;

	r = ((rgb>>16)&0xFF)/255.0;
	g = ((rgb>>8)&0xFF)/255.0;
	b = ((rgb)&0xFF)/255.0;

	rgbMax = r;
	if (g > rgbMax) {
		rgbMax = g;
	}
	if (b > rgbMax) {
		rgbMax = b;
	}

	rgbMin = r;
	if (g < rgbMin) {
		rgbMin = g;
	}
	if (b < rgbMin) {
		rgbMin = b;
	}

	hsv->v = rgbMax;

	if (rgbMax != 0.0) {
		hsv->s = (rgbMax - rgbMin) / rgbMax;
	} else {
		hsv->s = 0.0;
	}

	if (hsv->s == 0.0) {
		hsv->h = -1.0;
	} else {
		FLOAT_T delta = rgbMax - rgbMin;

		if (r == rgbMax) {
			hsv->h = (g - b) / delta;
		} else if (g == rgbMax) {
			hsv->h = 2.0 + (b - r) / delta;
		} else if (b == rgbMax) {
			hsv->h = 4.0 + (r - g) / delta;
		}

		hsv->h = hsv->h * 60.0;

		if (hsv->h < 0.0) {
			hsv->h = hsv->h + 360;
		}
	}
}


static void Fill_hsv(
        wIndex_t segCnt,
        trkSeg_p segPtr,
        hsv_t * hsvP )
{
	int inx;

	max_s = 0.0;
	max_v = 0.0;
	for ( inx=0; inx<segCnt; inx++ ) {
		Rgb2hsv( segPtr[inx].color, &hsvP[inx] );
		if ( hsvP[inx].h >= 0 ) {
			if ( max_s < hsvP[inx].s ) {
				max_s = hsvP[inx].s;
			}
			if ( max_v < hsvP[inx].v ) {
				max_v = hsvP[inx].v;
			}
		}
	}
}

EXPORT void RecolorSegs(
        wIndex_t cnt,
        trkSeg_p segs,
        wDrawColor color )
{
	long rgb;
	wIndex_t inx;
	hsv_t hsv0;
	FLOAT_T h, s, v;

	DYNARR_SET( hsv_t, hsv_da, cnt );
	Fill_hsv( cnt, segs, &hsv(0) );
	rgb = color;
	Rgb2hsv( rgb, &hsv0 );
	h = hsv0.h;
	if ( max_s > 0.25 ) {
		s = hsv0.s/max_s;
	} else {
		s = 1.0;
	}
	if ( max_v > 0.25 ) {
		v = hsv0.v/max_v;
	} else {
		v = 1.0;
	}
	for ( inx=0; inx<cnt; inx++,segs++ ) {
		hsv0 = hsv(inx);
		if ( hsv0.h < 0 ) { /* ignore black */
			continue;
		}
		hsv0.h = h;
		hsv0.s *= s;
		hsv0.v *= v;
		Hsv2rgb( hsv0, &rgb );
		segs->color = rgb;
	}
}



/****************************************************************************
 *
 * Input/Output
 *
 ****************************************************************************/


static void AppendPath( signed char c )
{
	if (pathPtr == NULL) {
		pathMax = 100;
		pathPtr = (signed char*)MyMalloc( pathMax );
	} else if (pathCnt >= pathMax) {
		pathMax += 100;
		pathPtr = (signed char*)MyRealloc( pathPtr, pathMax );
	}
	pathPtr[pathCnt++] = c;
}


/**
 * Read the lines of an object or definition up to END$SEGS: its segments, and
 * into globals its end points, paths, special and custom information and
 * description offset.
 *
 * \param segs_p OUT the segments, which own their points and text. Has to be
 * empty and without storage: a reused slot would still hold the pointers of
 * its last segment. The caller frees it with CleanSegs(), or takes the
 * segments over and frees only the array. Empty if FALSE is returned
 * \return FALSE if a line can't be read; the rest of the lines are skipped
 */
EXPORT BOOL_T ReadSegs( dynArr_t * segs_p )
{
	char *cp, *cpp;
	BOOL_T rc=TRUE;
	trkSeg_p s;
	long rgb;
	int i;
	DIST_T elev0, elev1;
	BOOL_T isPolyV1, isPolyV2;
	char type;
	char * plain_text;
	long option;
	BOOL_T subsegs = FALSE;

	descriptionOff = zero;
	tempSpecial[0] = '\0';
	tempCustom[0] = '\0';
	CHECK( segs_p->ptr == NULL );
	TempEndPtsReset();
	pathCnt = 0;
	AppendPath(0);	// End of all paths
	while ( rc && ((cp = GetNextLine()) != NULL) ) {
		while (isspace(*cp)) { cp++; }
		BOOL_T hasElev = FALSE;
		BOOL_T improvedEnds = FALSE;
		if ( IsEND( END_SEGS ) ) {
			return TRUE;
		}
		if ( strncmp(cp, "SUBSEGS", 7) == 0) {
			subsegs = TRUE;
			continue;
		}
		if (strncmp (cp, "SUBSEND", 7) == 0) {
			subsegs = FALSE;
			continue;
		}
		if ( *cp == '\0' || *cp == '\n' || *cp == '#' ) {
			continue;
		}
		if (subsegs) { continue; }
		type = *cp++;
		improvedEnds = isPolyV2 = hasElev = isPolyV1 = FALSE;
		if ( isdigit( *cp ) ) {
			long iVersion = strtol( cp, &cp, 10 );
			if ( iVersion >= 3 ) {
				hasElev = isPolyV1 = TRUE;
			}
			if ( iVersion >= 4 ) {
				improvedEnds = isPolyV2 = TRUE;
			}
			if ( iVersion >= 5 ) {
				customLineReorder = TRUE;
			}
			if ( iVersion > 5 ) {
				InputError( _("Invalid segment version number, maximum is %d"), TRUE, 5 );
				break;
			}
		}
		switch (type) {
		case SEG_STRLIN:
		case SEG_TBLEDGE:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = type;
			if ( !GetArgs( cp, hasElev?"lwpfpf":"lwpYpY",
			               &rgb, &s->lineWidth, &s->u.l.pos[0], &elev0, &s->u.l.pos[1], &elev1 ) ) {
				rc = FALSE;
				break;
			}
			s->u.l.option = 0;
			s->color = rgb;
			break;
		case SEG_DIMLIN:
		case SEG_BENCH:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = type;
			if ( !GetArgs( cp, hasElev?"lwpfpfl":"lwpYpYZ",
			               &rgb, &s->lineWidth, &s->u.l.pos[0], &elev0, &s->u.l.pos[1], &elev1,
			               &option ) ) {
				rc = FALSE;
				break;
			}
			if ( type == SEG_DIMLIN ) {
				s->u.l.option = option;
			} else {
				s->u.l.option = BenchInputOption(option);
			}
			s->color = rgb;
			break;
		case SEG_CRVLIN:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = SEG_CRVLIN;
			if ( !GetArgs( cp, hasElev?"lwfpfff":"lwfpYff",
			               &rgb, &s->lineWidth,
			               &s->u.c.radius,
			               &s->u.c.center,
			               &elev0,
			               &s->u.c.a0, &s->u.c.a1 ) ) {
				rc = FALSE;
				break;
			}
			s->color = rgb;
			break;
		case SEG_STRTRK:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = SEG_STRTRK;
			DYNARR_INIT( trkSeg_t, s->bezSegs );
			if ( !GetArgs( cp, hasElev?"lwpfpf":"lwpYpY",
			               &rgb, &s->lineWidth,
			               &s->u.l.pos[0], &elev0,
			               &s->u.l.pos[1], &elev1 ) ) {
				rc = FALSE;
				break;
			}
			s->color = rgb;
			break;
		case SEG_CRVTRK:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = SEG_CRVTRK;
			DYNARR_INIT( trkSeg_t, s->bezSegs );
			if ( !GetArgs( cp, hasElev?"lwfpfff":"lwfpYff",
			               &rgb, &s->lineWidth,
			               &s->u.c.radius,
			               &s->u.c.center,
			               &elev0,
			               &s->u.c.a0, &s->u.c.a1 ) ) {
				rc = FALSE;
				break;
			}
			s->color = rgb;
			break;
		case SEG_JNTTRK:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = SEG_JNTTRK;
			if ( !GetArgs( cp, hasElev?"lwpffffffl":"lwpYfffffl",
			               &rgb, &s->lineWidth,
			               &s->u.j.pos,
			               &elev0,
			               &s->u.j.angle,
			               &s->u.j.l0,
			               &s->u.j.l1,
			               &s->u.j.R,
			               &s->u.j.L,
			               &option ) ) {
				rc = FALSE;
				break;
			}
			s->u.j.negate = ( option&1 )!=0;
			s->u.j.flip = ( option&2 )!=0;
			s->u.j.Scurve = ( option&4 )!=0;
			s->color = rgb;
			break;
		case SEG_BEZTRK:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10);
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type=SEG_BEZTRK;
			DYNARR_INIT( trkSet_t, s->bezSegs );
			if ( !GetArgs( cp, "lwpppp",
			               &rgb, &s->lineWidth,
			               &s->u.b.pos[0],
			               &s->u.b.pos[1],
			               &s->u.b.pos[2],
			               &s->u.b.pos[3])) {
				rc = FALSE;
				break;
			}
			s->color = rgb;
			break;
		case SEG_BEZLIN:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10);
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type=SEG_BEZLIN;
			DYNARR_INIT( trkSet_t, s->bezSegs );
			if ( !GetArgs( cp, "lwpppp",
			               &rgb, &s->lineWidth,
			               &s->u.b.pos[0],
			               &s->u.b.pos[1],
			               &s->u.b.pos[2],
			               &s->u.b.pos[3])) {
				rc = FALSE;
				break;
			}
			s->color = rgb;
			break;
		case SEG_FILCRCL:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = SEG_FILCRCL;
			if ( !GetArgs( cp, hasElev?"lwfpf":"lwfpY",
			               &rgb, &s->lineWidth,
			               &s->u.c.radius,
			               &s->u.c.center,
			               &elev0 ) ) {
				rc = FALSE;
				/*??*/break;
			}
			s->u.c.a0 = 0.0;
			s->u.c.a1 = 360.0;
			s->color = rgb;
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = type;
			s->u.p.polyType = FREEFORM;
			if ( !GetArgs( cp,
			               isPolyV2?"lwdd":"lwdX",
			               &rgb,
			               &s->lineWidth,
			               &s->u.p.cnt,
			               &s->u.p.polyType) ) {
				rc = FALSE;
				/*??*/break;
			}
			s->color = rgb;
			s->u.p.pts = (pts_t*)MyMalloc( s->u.p.cnt * sizeof (pts_t) );
			for ( i=0; i<s->u.p.cnt; i++ ) {
				cp = GetNextLine();
				if (cp == NULL ||
				    !GetArgs( cp,
// TODO: does elev belong here instead of the seg header?
				              isPolyV2?"pdY":isPolyV1?"pXf":"pXY",
				              &s->u.p.pts[i].pt,
				              &s->u.p.pts[i].pt_type,
				              &elev0 )) {
					rc = FALSE;
				}
			}
			s->u.p.angle = 0.0;
			s->u.p.orig = zero;
			break;
		case SEG_TEXT:
			DYNARR_APPEND( trkSeg_t, *segs_p, 10 );
			s = &DYNARR_LAST( trkSeg_t, *segs_p );
			s->type = type;
			s->u.t.fontP = NULL;
			if ( !GetArgs( cp, "lpfdfqc", &rgb, &s->u.t.pos, &s->u.t.angle, &s->u.t.boxed,
			               &s->u.t.fontSize, &plain_text, &cpp ) ) {
				rc = FALSE;
				/*??*/break;
			}
			// GetArgs() allocated the text
			s->u.t.string = plain_text;
			s->color = rgb;
			s->u.t.filled = FALSE;
			s->bg_color = wDrawColorWhite;
			if (cpp) {
				if (!GetArgs(cpp, "dl", &s->u.t.filled, &rgb)) {
					rc = FALSE;
					break;
				}
				s->bg_color = rgb;
			}
			break;
		case SEG_UNCEP:
		case SEG_CONEP:
			rc = GetEndPtArg( cp, type, improvedEnds );
			break;
		case SEG_PATH:
			while (isspace(*cp)) { cp++; }
			if (*cp == '\"') { cp++; }
			pathCnt--;	// Overwrite previous terminator
			while ( *cp != '\"') { AppendPath((signed char)*cp++); }	// Name of path
			AppendPath(0);						// End of name
			cp++;
			while (1) {
				i = (int)strtol(cp, &cpp, 10);
				if (cp == cpp)
					/*??*/{ break; }
				cp = cpp;
				AppendPath( (signed char)i );			// Segment # of path component
			}
			AppendPath( 0 );	// End of last path components
			AppendPath( 0 );	// End of path
			AppendPath( 0 );	// End of all paths
			break;
		case SEG_SPEC:
			strncpy( tempSpecial, cp+1, sizeof tempSpecial - 1 );
			break;
		case SEG_CUST:
			strncpy( tempCustom, cp+1, sizeof tempCustom - 1 );
			break;
		case SEG_DOFF:
			if ( !GetArgs( cp, "ff", &descriptionOff.x, &descriptionOff.y ) ) {
				rc = FALSE;
				/*??*/break;
			}
			break;
		default:
			InputError( _("Unknown segment type: %c"), TRUE, type );
			rc = FALSE;
			break;
		}
	}
// We've hit an InputError.
// The user may have chosen to not continue (paramFile == NULL)
// Otherwise we have to flush until we see END$SEGS

	while ( GetNextLine() && !IsEND( END_SEGS ) );	// Chomp, Chomp

	CleanSegs( segs_p );
	return FALSE;
}

/**
 * ReadSegs() for an object that keeps none of the segments, only the globals:
 * most track types have just their end points there.
 *
 * \return FALSE if a line can't be read
 */
EXPORT BOOL_T ReadSegsEndPts( void )
{
	dynArr_t segs_da;
	DYNARR_INIT( trkSeg_t, segs_da );
	BOOL_T rc = ReadSegs( &segs_da );
	CleanSegs( &segs_da );
	return rc;
}

EXPORT BOOL_T WriteSegs(
        FILE * f,
        wIndex_t segCnt,
        trkSeg_p segs )
{
	return WriteSegsEnd(f,segCnt,segs,TRUE);
}


EXPORT BOOL_T WriteSegsEnd(
        FILE * f,
        wIndex_t segCnt,
        trkSeg_p segs, BOOL_T writeEnd)

{
	int i, j;
	BOOL_T rc = TRUE;
	long option;
	char * escaped_text;
	const char* trackText;

	for ( i=0; i<segCnt; i++ ) {
		switch ( segs[i].type ) {
		case SEG_STRTRK:
			rc &= fprintf( f, "\t%c %lu %0.6f %0.6f %0.6f %0.6f %0.6f\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.l.pos[0].x, segs[i].u.l.pos[0].y,
			               segs[i].u.l.pos[1].x, segs[i].u.l.pos[1].y ) > 0;
			break;
		case SEG_STRLIN:
		case SEG_TBLEDGE:
			rc &= fprintf( f, "\t%c3 %lu %0.6f %0.6f %0.6f 0 %0.6f %0.6f 0\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.l.pos[0].x, segs[i].u.l.pos[0].y,
			               segs[i].u.l.pos[1].x, segs[i].u.l.pos[1].y ) > 0;
			break;
		case SEG_DIMLIN:
			rc &= fprintf( f, "\t%c3 %lu %0.6f %0.6f %0.6f 0 %0.6f %0.6f 0 %ld\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.l.pos[0].x, segs[i].u.l.pos[0].y,
			               segs[i].u.l.pos[1].x, segs[i].u.l.pos[1].y,
			               segs[i].u.l.option ) > 0;
			break;
		case SEG_BENCH:
			rc &= fprintf( f, "\t%c3 %lu %0.6f %0.6f %0.6f 0 %0.6f %0.6f 0 %ld\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.l.pos[0].x, segs[i].u.l.pos[0].y,
			               segs[i].u.l.pos[1].x, segs[i].u.l.pos[1].y,
			               BenchOutputOption(segs[i].u.l.option) ) > 0;
			break;
		case SEG_CRVTRK:
			rc &= fprintf( f, "\t%c %lu %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.c.radius,
			               segs[i].u.c.center.x, segs[i].u.c.center.y,
			               segs[i].u.c.a0, segs[i].u.c.a1 ) > 0;
			break;
		case SEG_JNTTRK:
			option = (segs[i].u.j.negate?1:0) + (segs[i].u.j.flip?2:0) +
			         (segs[i].u.j.Scurve?4:0);
			rc &= fprintf( f,
			               "\t%c %lu %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %ld\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.j.pos.x, segs[i].u.j.pos.y,
			               segs[i].u.j.angle,
			               segs[i].u.j.l0,
			               segs[i].u.j.l1,
			               segs[i].u.j.R,
			               segs[i].u.j.L,
			               option )>0;
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			rc &= fprintf( f,
			               "\t%c3 %lu %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f %0.6f\n",
			               segs[i].type, segs[i].color,
			               segs[i].lineWidth,
			               segs[i].u.l.pos[0].x, segs[i].u.l.pos[0].y,
			               segs[i].u.l.pos[1].x, segs[i].u.l.pos[1].y,
			               segs[i].u.l.pos[2].x, segs[i].u.l.pos[2].y,
			               segs[i].u.l.pos[3].x, segs[i].u.l.pos[3].y ) > 0;
			rc &= fprintf(f,"\tSUBSEGS\n");
			rc &= WriteSegsEnd(f,segs[i].bezSegs.cnt,
			                   &DYNARR_N(trkSeg_t,segs[i].bezSegs,0), FALSE);
			rc &= fprintf(f,"\tSUBSEND\n");
			break;
		case SEG_CRVLIN:
			rc &= fprintf( f, "\t%c3 %lu %0.6f %0.6f %0.6f %0.6f 0 %0.6f %0.6f\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.c.radius,
			               segs[i].u.c.center.x, segs[i].u.c.center.y,
			               segs[i].u.c.a0, segs[i].u.c.a1 ) > 0;

			break;
		case SEG_FILCRCL:
			rc &= fprintf( f, "\t%c3 %lu %0.6f %0.6f %0.6f %0.6f 0\n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.c.radius,
			               segs[i].u.c.center.x, segs[i].u.c.center.y ) > 0;
			break;
		case SEG_POLY:
		case SEG_FILPOLY:
// TODO: to be consistent, we should add a dummy 0 for elev. See ReadSegs/SEG_POLY
			rc &= fprintf( f, "\t%c4 %lu %0.6f %d %d \n",
			               segs[i].type, segs[i].color, segs[i].lineWidth,
			               segs[i].u.p.cnt, segs[i].u.p.polyType ) > 0;
			for ( j=0; j<segs[i].u.p.cnt; j++ )
				rc &= fprintf( f, "\t\t%0.6f %0.6f %d\n",
				               segs[i].u.p.pts[j].pt.x, segs[i].u.p.pts[j].pt.y,
				               segs[i].u.p.pts[j].pt_type ) > 0;
			break;
		case SEG_TEXT: /* 0pf0fq */
			trackText = segs[i].u.t.string;
			escaped_text = ConvertToEscapedText(trackText);
			rc &= fprintf( f, "\t%c %lu %0.6f %0.6f %0.6f %d %0.6f \"%s\" %d %lu\n",
			               segs[i].type, segs[i].color,
			               segs[i].u.t.pos.x, segs[i].u.t.pos.y, segs[i].u.t.angle,
			               segs[i].u.t.boxed, segs[i].u.t.fontSize,
			               escaped_text, segs[i].u.t.filled, segs[i].bg_color ) > 0;
			MyFree(escaped_text);
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in WriteSegsEnd\n",
			                      segs[i].type ) )
			break;
		}
	}
	if (writeEnd) { rc &= fprintf( f, "\t%s\n", END_SEGS )>0; }
	return rc;
}


/**
 * Dispatch a segment-geometry operation (distance/length/draw/etc., see
 * segProc_e) to the type-specific implementation for `segPtr`. Handles
 * seven of the SEG_* types (trkseg.h): the four real track types
 * (SEG_STRTRK/SEG_CRVTRK/SEG_JNTTRK/SEG_BEZTRK) and their three
 * decorative-line counterparts (SEG_STRLIN/SEG_CRVLIN/SEG_BEZLIN, drawn
 * the same way but not real connectivity geometry). Anything else in
 * the SEG_* list (SEG_POLY, SEG_BENCH, SEG_TEXT, SEG_TBLEDGE, ...) has
 * no case here at all and CHECKMSG(FALSE, ...)-aborts the whole
 * program -- this is a genuine "should never happen" assertion, not a
 * graceful fallback, so callers walking a segment array from data that
 * isn't guaranteed to only contain these seven types (e.g. a turnout/
 * compound part's own PATH -- see IsSegTrack()'s doc comment and
 * GetParamsTurnout(), cturnout.c) must filter first, not assume every
 * segment they encounter is safe to pass here. Confirmed via a real
 * crash report, SF #778.
 *
 * \param[in] cmd which operation to perform
 * \param[in] segPtr the segment; must be one of the seven types above
 * \param[in,out] data operation-specific input/output, see segProcData_t
 */
EXPORT void SegProc(
        segProc_e cmd,
        trkSeg_p segPtr,
        segProcData_p data )
{
	switch (segPtr->type) {
	case SEG_STRTRK:
	case SEG_STRLIN:
		StraightSegProc( cmd, segPtr, data );
		break;
	case SEG_CRVTRK:
	case SEG_CRVLIN:
		CurveSegProc( cmd, segPtr, data );
		break;
	case SEG_JNTTRK:
		JointSegProc( cmd, segPtr, data );
		break;
	case SEG_BEZTRK:
	case SEG_BEZLIN:
		BezierSegProc( cmd, segPtr, data);
		break;
	default:
		CHECKMSG( FALSE, ( "SegProg( %d )", segPtr->type ) );
		break;
	}
}



/*
 *	Draw Segs
 */

EXPORT void DrawDimLine(
        drawCmd_p d,
        coOrd p0,
        coOrd p1,
        char * dimP,
        wFontSize_t fs,
        FLOAT_T middle,
        wDrawWidth width,
        wDrawColor color,
        long option )
{
	ANGLE_T a0, a1;
	wFont_p fp;
	coOrd size, p, pc;
	DIST_T dist, dist1, fx, fy;
	POS_T x, y;
	coOrd textsize;

	if ( middle < 0.0 ) { middle = 0.0; }
	if ( middle > 1.0 ) { middle = 1.0; }
	a0 = FindAngle( p0, p1 );
	dist = fs/144.0;

	if ( ( option & 0x10 ) == 0 ) {
		Translate( &p, p0, a0-45, dist );
		DrawLine( d, p0, p, width, color );
		Translate( &p, p0, a0+45, dist );
		DrawLine( d, p0, p, width, color );
	}
	if ( ( option & 0x20 ) == 0 ) {
		Translate( &p, p1, a0-135, dist );
		DrawLine( d, p1, p, width, color );
		Translate( &p, p1, a0+135, dist );
		DrawLine( d, p1, p, width, color );
	}

	if ( fs < 2*d->scale ) {
		DrawLine( d, p0, p1, 0, color );
		return;
	}
	fp = wStandardFont( (option&0x01)?F_TIMES:F_HELV, FALSE, FALSE );
	dist =	FindDistance( p0, p1 );
	DrawTextSize( &mainD, dimP, fp, fs, TRUE, &textsize );
	size.x = textsize.x/2.0;
	size.y = textsize.y/2.0;
	dist1 = FindDistance( zero, size );
	if ( dist <= dist1*1.5 ) {
		DrawLine( d, p0, p1, width, color );
		coOrd s_pos;
		s_pos.x = (p1.x-p0.x)*middle+p0.x;
		s_pos.y = (p1.y-p0.y)*middle+p0.y;
		ANGLE_T a = FindAngle(p0,p1);
		Translate(&s_pos,s_pos,a+90,textsize.y/2);
		DrawString( d, s_pos, 0.0, dimP, fp, fs, color );
		return;
	}
	a1 = FindAngle( zero, size );
	p.x = p0.x+(p1.x-p0.x)*middle;
	p.y = p0.y+(p1.y-p0.y)*middle;
	pc = p;
	p.x -= size.x;
	p.y -= size.y;
	fx = fy = 1;
	if (a0>180) {
		a0 = a0-180;
		fx = fy = -1;
	}
	if (a0>90) {
		a0 = 180-a0;
		fy *= -1;
	}
	if (a0>a1) {
		x = size.x;
		y = x * tan(D2R(90-a0));
	} else {
		y = size.y;
		x = y * tan(D2R(a0));
	}
	DrawString( d, p, 0.0, dimP, fp, fs, color );
	p = pc;
	p.x -= fx*x;
	p.y -= fy*y;
	DrawLine( d, p0, p, width, color );
	p = pc;
	p.x += fx*x;
	p.y += fy*y;
	DrawLine( d, p, p1, width, color );
}

/*
 * Display the array of segments.
 * Note that Bezier segments in particular contain sub-arrays of Curve and Straight segments.
 */
EXPORT void DrawSegsO(
        drawCmd_p d,
        track_p trk,
        coOrd orig,
        ANGLE_T angle,
        trkSeg_p segPtr,
        wIndex_t segCnt,
        DIST_T trackGauge,
        wDrawColor color,
        long options )
{
	wIndex_t i;
	coOrd p0, p1, p2, p3, c;
	ANGLE_T a0;
	wDrawColor color1, color2;
	DIST_T factor = d->dpi/d->scale;
	trkSeg_p tempPtr;

	long option;
	wFontSize_t fs;

	wBool_t bFill,bThick;

	for (i=0; i<segCnt; i++,segPtr++ ) {
		if (color == wDrawColorBlack) {
			color1 = segPtr->color;
			color2 = wDrawColorBlack;
		} else {
			color1 = color2 = color;
		}
		wDrawWidth thick = 3;
//#ifdef WINDOWS
//		thick *= (LWIDTH_T)(d->dpi/BASE_DPI);
//#endif
		switch (segPtr->type) {
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
		case SEG_STRTRK:
			REORIGIN( p0, segPtr->u.l.pos[0], angle, orig )
			REORIGIN( p1, segPtr->u.l.pos[1], angle, orig )
			switch (segPtr->type) {
			case SEG_STRTRK:
				if (color1 == wDrawColorBlack) {
					color1 = normalColor;
				}
				if (options&DTS_CENTERONLY) {
					DrawLine( d, p0, p1, thick, color1 );
					break;
				}
				if ( segPtr->color == wDrawColorWhite ) { break; }
				DrawStraightTrack( d,
				                   p0, p1,
				                   FindAngle(p1, p0 ),
				                   trk, color, options );
				break;
			case SEG_STRLIN:;
				wDrawWidth w;
				if (segPtr->lineWidth < 0) {
					w = (int)floor(-segPtr->lineWidth + 0.5);
				} else {
					w = (int)floor(segPtr->lineWidth * factor + 0.5);
				}
				DrawLine( d, p0, p1, (d->options&DC_THICK)?thick:w, color1 );
				break;
			case SEG_DIMLIN:
			case SEG_BENCH:
			case SEG_TBLEDGE:
				if ( (d->options&DC_SEGTRACK) ) {
					tempPtr = CaptureSeg( d );
					memcpy( tempPtr, segPtr, sizeof segPtr[0] );
					tempPtr->u.l.pos[0] = p0;
					tempPtr->u.l.pos[1] = p1;
				} else {
					switch ( segPtr->type ) {
					case SEG_DIMLIN:
						fs = descriptionFontSize*4;
						option = segPtr->u.l.option;
						fs /= (option==0?8:option==1?4:option==2?2:1);
						if ( fs < 2 ) {
							fs = 2;
						}
						DrawDimLine( d, p0, p1, FormatDistance(FindDistance(p0,p1)), fs, 0.5,
						             (d->options&DC_THICK)?thick:0, color, option & 0x00 );
						break;
					case SEG_BENCH:
						DrawBench( d, p0, p1, color1, color2, options, segPtr->u.l.option );
						break;
					case SEG_TBLEDGE:
						// DrawLine( d, p0, p1, (wDrawWidth)floor(3.0/BASE_DPI*d->dpi+0.5), color );
						DrawLine(d, p0, p1, 3, color);
						break;
					default:
						if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
						LOG( log_trkseg, 1, ( "unexpected seg type %d in DrawSegsO\n", segPtr->type ) )
						break;
					}
				}
				break;
			default:
				if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
				LOG( log_trkseg, 1, ( "unexpected seg type %d in DrawSegsO\n", segPtr->type ) )
				break;
			}
			break;
		case SEG_CRVLIN:
		case SEG_CRVTRK:
			a0 = NormalizeAngle(segPtr->u.c.a0 + angle);
			REORIGIN( c, segPtr->u.c.center, angle, orig );
			if (segPtr->type == SEG_CRVTRK) {
				if (color1 == wDrawColorBlack) {
					color1 = normalColor;
				}
				p0.x = p0.y = p1.x = p1.y = 0;
				if (options&DTS_CENTERONLY) {
					DrawArc( d, c, fabs(segPtr->u.c.radius), a0, segPtr->u.c.a1,
					         FALSE, thick, color1 );
					break;
				}
				if ( segPtr->color == wDrawColorWhite ) { break; }
				DrawCurvedTrack( d,
				                 c,
				                 fabs(segPtr->u.c.radius),
				                 a0, segPtr->u.c.a1,
				                 trk, color, options );
			} else {
				wDrawWidth w;
				if (segPtr->lineWidth < 0) {
					w = (int)floor(-segPtr->lineWidth + 0.5);
				} else {
					w = (int)floor(segPtr->lineWidth * factor + 0.5);
				}
				DrawArc( d, c, fabs(segPtr->u.c.radius), a0, segPtr->u.c.a1,
				         FALSE, (d->options&DC_THICK)?thick:w, color1 );
			}
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			if (segPtr->type == SEG_BEZTRK) {
				if (color1 == wDrawColorBlack) {
					color1 = normalColor;
				}
				if ( segPtr->color == wDrawColorWhite ) {
					break;
				}
			}
			//else {
			REORIGIN(p0,segPtr->u.b.pos[0],angle,orig);
			REORIGIN(p1,segPtr->u.b.pos[1],angle,orig);
			REORIGIN(p2,segPtr->u.b.pos[2],angle,orig);
			REORIGIN(p3,segPtr->u.b.pos[3],angle,orig);
			//}

			for(int j=0; j<segPtr->bezSegs.cnt; j++) {   //Loop through sub Segs
				tempPtr = &DYNARR_N(trkSeg_t,segPtr->bezSegs,j);
				switch (tempPtr->type) {
				case SEG_CRVTRK:
				case SEG_CRVLIN:
					a0 = NormalizeAngle(tempPtr->u.c.a0 + angle);
					REORIGIN( c, tempPtr->u.c.center, angle, orig );
					if (tempPtr->type == SEG_CRVTRK) {
						if (color1 == wDrawColorBlack)	{ color1 = normalColor; }
						p0.x = p0.y = p1.x = p1.y = 0;
						if (options&DTS_CENTERONLY) {
							DrawArc( d, c, fabs(tempPtr->u.c.radius), a0, tempPtr->u.c.a1,
							         FALSE, thick, color1 );
							break;
						}
						if ( tempPtr->color == wDrawColorWhite ) { break; }
						DrawCurvedTrack( d,
						                 c,
						                 fabs(tempPtr->u.c.radius),
						                 a0, tempPtr->u.c.a1,
						                 trk, color, options );
					} else if (tempPtr->type == SEG_CRVLIN) {
						wDrawWidth w;
						if (tempPtr->lineWidth < 0) {
							w = (int)floor(-tempPtr->lineWidth + 0.5);
						} else {
							w = (int)floor(tempPtr->lineWidth*factor+0.5);
						}
						DrawArc( d, c, fabs(tempPtr->u.c.radius), a0, tempPtr->u.c.a1,
						         FALSE, (d->options&DC_THICK)?thick:w, color1 );
					}
					break;
				case SEG_STRTRK:
					if (color1 == wDrawColorBlack)	{ color1 = normalColor; }
					REORIGIN(p0,tempPtr->u.l.pos[0], angle, orig);
					REORIGIN(p1,tempPtr->u.l.pos[1], angle, orig);
					if (options&DTS_CENTERONLY) {
						DrawLine( d, p0, p1, thick, color1 );
						break;
					}
					if ( tempPtr->color == wDrawColorWhite ) { break; }
					DrawStraightTrack( d, p0, p1,
					                   FindAngle(p1,p0),
					                   trk,color,options);
					break;
				case SEG_STRLIN:
					REORIGIN(p0,tempPtr->u.l.pos[0], angle, orig);
					REORIGIN(p1,tempPtr->u.l.pos[1], angle, orig);
					wDrawWidth w;
					if (tempPtr->lineWidth < 0) {
						w = (int)floor(-tempPtr->lineWidth+0.5);
					} else {
						w = (int)floor(tempPtr->lineWidth*factor+0.5);
					}
					DrawLine( d, p0, p1, (d->options&DC_THICK)?thick:w, color1 );
					break;
				default:
					if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
					LOG( log_trkseg, 1, ( "unexpected seg type %d in DrawSegsO bezier subseg\n",
					                      tempPtr->type ) )
					break;
				}
			}
			break;
		case SEG_JNTTRK:
			REORIGIN( p0, segPtr->u.j.pos, angle, orig );
			DrawJointTrack( d, p0, NormalizeAngle(segPtr->u.j.angle+angle), segPtr->u.j.l0,
			                segPtr->u.j.l1, segPtr->u.j.R, segPtr->u.j.L, segPtr->u.j.negate,
			                segPtr->u.j.flip, segPtr->u.j.Scurve, NULL, -1, -1, trackGauge, color1,
			                options );
			break;
		case SEG_TEXT:
			REORIGIN( p0, segPtr->u.t.pos, angle, orig )
			DrawMultiString( d, p0, segPtr->u.t.string, segPtr->u.t.fontP,
			                 segPtr->u.t.fontSize, color1, segPtr->u.t.boxed, segPtr->u.t.filled,
			                 segPtr->bg_color, NormalizeAngle(angle + segPtr->u.t.angle),
			                 NULL, NULL );
			break;
		case SEG_FILPOLY:
		case SEG_POLY:
			;
			/* Note: if we call tempSegDrawFillPoly we get a nasty bug
			/+ because we don't make a private copy of p.pts */
			coOrd *tempPts = malloc(sizeof(coOrd)*segPtr->u.p.cnt);
			int *tempTypes = malloc(sizeof(int)*segPtr->u.p.cnt);
//				coOrd tempPts[segPtr->u.p.cnt];
			for (int j=0; j<segPtr->u.p.cnt; j++) {
				REORIGIN( tempPts[j], segPtr->u.p.pts[j].pt, angle, orig );
				tempTypes[j] = segPtr->u.p.pts[j].pt_type;
			}
			bFill = (segPtr->type == SEG_FILPOLY);
			if ( (d->options&DC_SIMPLE) && programMode != MODE_TRAIN ) {
				bFill = FALSE;
			}

			// If we are drawing highlights for Select, don't fill just edges
			bThick = d->options&DC_THICK;
			if (&tempD == d && ( color == wDrawColorPreviewSelected
			                     || color == wDrawColorPreviewUnselected || color == selectedColor)) {
				bFill = FALSE;
				bThick = TRUE;
			}

			wDrawWidth w;
			if (segPtr->lineWidth < 0) {
				w = (int)floor(-segPtr->lineWidth + 0.5);
			} else {
				w = (int)floor(segPtr->lineWidth * factor + 0.5);
			}
			drawFill_e eOptFill;
			if ( bFill ) {
				eOptFill = DRAW_FILL;
			} else if ( segPtr->u.p.polyType == POLYLINE ) {
				eOptFill = DRAW_OPEN;
			} else {
				eOptFill = DRAW_CLOSED;
			}
			DrawPoly( d, segPtr->u.p.cnt, tempPts, tempTypes, color1, bThick?thick:w,
			          eOptFill );
			free(tempPts);
			free(tempTypes);

			break;
		case SEG_FILCRCL:
			REORIGIN( c, segPtr->u.c.center, angle, orig )
			bFill = TRUE;
			if ( (d->options&DC_SIMPLE) && programMode != MODE_TRAIN ) {
				bFill = FALSE;
			}

			// If we are drawing highlights for Select, don't fill just edges
			bThick = d->options&DC_THICK;
			if (&tempD == d && (color == wDrawColorPreviewSelected
			                    || color == wDrawColorPreviewUnselected || color == selectedColor)) {
				bFill = FALSE;
				bThick = TRUE;
			}
			if ( bFill ) {
				DrawFillCircle( d, c, fabs(segPtr->u.c.radius), color1 );
			} else {
				DrawArc( d, c, fabs(segPtr->u.c.radius), 0, 360,
				         FALSE, bThick?thick:(wDrawWidth)0, color1 );
			}
			break;
		default:
			if ( log_trkseg < 0 ) { log_trkseg = LogFindIndex( "trkseg" ); }
			LOG( log_trkseg, 1, ( "unexpected seg type %d in DrawSegsO\n", segPtr->type ) )
			break;
		}
	}
}


/*
 * Draw Segments without setting DTS_ options.
 */

EXPORT void DrawSegs(
        drawCmd_p d,
        coOrd orig,
        ANGLE_T angle,
        trkSeg_p segPtr,
        wIndex_t segCnt,
        DIST_T trackGauge,
        wDrawColor color )
{

	DrawSegsO( d, NULL, orig, angle, segPtr, segCnt, trackGauge, color,
	           DTS_LEFT|DTS_RIGHT );
}

/*
 * Draw Segments from a DynArr
 */

EXPORT void DrawSegsDA(
        drawCmd_p d,
        track_p trk,
        coOrd orig,
        ANGLE_T angle,
        dynArr_t *da,
        DIST_T trackGauge,
        wDrawColor color,
        long options )
{

	if ( da->cnt > 0 ) {
		DrawSegsO( d, trk, orig, angle, &DYNARR_N(trkSeg_t,*da,0), da->cnt,
		           trackGauge, color, options );
	}
}

/**
 * Add an empty segment to the array a drawing command captures into, for
 * tempSegDrawFuncs and DC_SEGTRACK.
 *
 * \param d IN the drawing command; its segs_p is set
 * \return the new segment, to be filled in. Valid until the next one is added
 */
EXPORT trkSeg_p CaptureSeg( drawCmd_p d )
{
	CHECK( d->segs_p != NULL );
	DYNARR_APPEND( trkSeg_t, *d->segs_p, 10 );
	return &DYNARR_LAST( trkSeg_t, *d->segs_p );
}

/**
 * Free an array of segments with all its segments own (FreeFilledDraw()).
 * Not for the preview, tempSegs_da: that owns nothing, DYNARR_RESET empties
 * it (Development Issues #132).
 *
 * \param seg_p IN OUT the array, empty and without storage afterwards
 */
EXPORT void CleanSegs(dynArr_t * seg_p)
{
	FreeFilledDraw( seg_p->cnt, seg_p->ptr );
	DYNARR_FREE( trkSeg_t, *seg_p );
}


EXPORT void CopyPoly(trkSeg_p p, wIndex_t segCnt)
{
	pts_t * newPts;
	for (int i=0; i<segCnt; i++,p++) {
		if ((p->type == SEG_POLY) || (p->type == SEG_FILPOLY)) {
			newPts = memdup( p->u.p.pts, p->u.p.cnt*sizeof (pts_t) );
			p->u.p.pts = newPts;
		}
		if ( p->type == SEG_TEXT ) {
			p->u.t.string = MyStrdup( p->u.t.string );
		}
	}
}


EXPORT wBool_t CompareSegs(
        trkSeg_p segPtr1,
        int segCnt1,
        trkSeg_p segPtr2,
        int segCnt2 )
{
	char * cp = message+strlen(message);
	if ( segCnt1 != segCnt2 ) {
		sprintf( cp, "SegCnt %d %d\n", segCnt1, segCnt2 );
		return FALSE;
	}
	char * cq = cp-2;;
	for ( int segInx = 0; segInx < segCnt1; segInx++ ) {
		cp = cq;
		sprintf( cp, "SEG:%d - ", segInx );
		cp += strlen( cp );
		trkSeg_p segP1 = &segPtr1[segInx];
		trkSeg_p segP2 = &segPtr2[segInx];
		REGRESS_CHECK_INT( "Type", segP1, segP2, type );
		REGRESS_CHECK_COLOR( "Color", segP1, segP2, color );
		switch( segP1->type ) {
		case SEG_DIMLIN:
		case SEG_TBLEDGE:
		case SEG_BENCH:
			// These don't have widths
			break;
		default:
			REGRESS_CHECK_WIDTH( "Width", segP1, segP2, lineWidth );
		}
		switch( segP1->type ) {
		case SEG_DIMLIN:
		case SEG_TBLEDGE:
			// These don't have color
			break;
		default:
			REGRESS_CHECK_COLOR( "Color", segP1, segP2, color );
		}
		switch( segP1->type ) {
		case SEG_STRTRK:
		case SEG_STRLIN:
		case SEG_DIMLIN:
		case SEG_BENCH:
		case SEG_TBLEDGE:
			REGRESS_CHECK_POS( "Pos[0]", segP1, segP2, u.l.pos[0] )
			REGRESS_CHECK_POS( "Pos[1]", segP1, segP2, u.l.pos[1] )
//			REGRESS_CHECK_POS( "Pos[2]", segP1, segP2, u.l.pos[2] )
//			REGRESS_CHECK_POS( "Pos[3]", segP1, segP2, u.l.pos[3] )
			// u.l.angle isn't read anywhere and isn't in the file, and
			// u.l.option only exists for these two types.
			if ( segP1->type == SEG_DIMLIN || segP1->type == SEG_BENCH ) {
				REGRESS_CHECK_INT( "Option", segP1, segP2, u.l.option )
			}
			break;
		case SEG_BEZTRK:
		case SEG_BEZLIN:
			REGRESS_CHECK_POS( "Pos[0]", segP1, segP2, u.b.pos[0] )
			REGRESS_CHECK_POS( "Pos[1]", segP1, segP2, u.b.pos[1] )
			REGRESS_CHECK_POS( "Pos[2]", segP1, segP2, u.b.pos[2] )
			REGRESS_CHECK_POS( "Pos[3]", segP1, segP2, u.b.pos[3] )
			break; // u.b
		case SEG_CRVLIN:
		case SEG_CRVTRK:
		case SEG_FILCRCL:
			REGRESS_CHECK_POS( "Center", segP1, segP2, u.c.center )
			REGRESS_CHECK_ANGLE( "A0", segP1, segP2, u.c.a0 )
			REGRESS_CHECK_ANGLE( "A1", segP1, segP2, u.c.a1 )
			REGRESS_CHECK_DIST( "Radius", segP1, segP2, u.c.radius )
			break; // u.c
		case SEG_JNTTRK:
			REGRESS_CHECK_POS( "Pos", segP1, segP2, u.j.pos )
			REGRESS_CHECK_ANGLE( "Angle", segP1, segP2, u.j.angle )
			REGRESS_CHECK_DIST( "R", segP1, segP2, u.j.R )
			REGRESS_CHECK_DIST( "L", segP1, segP2, u.j.L )
			REGRESS_CHECK_DIST( "L0", segP1, segP2, u.j.l0 )
			REGRESS_CHECK_DIST( "L1", segP1, segP2, u.j.l1 );
			REGRESS_CHECK_INT( "Flip", segP1, segP2, u.j.flip )
			REGRESS_CHECK_INT( "Negate", segP1, segP2, u.j.negate )
			REGRESS_CHECK_INT( "Scurve", segP1, segP2, u.j.Scurve )
			break; // u.j
		case SEG_TEXT:
			REGRESS_CHECK_POS( "Pos", segP1, segP2, u.t.pos )
			REGRESS_CHECK_ANGLE( "Angle", segP1, segP2, u.t.angle )
			// CHECK fontP
			REGRESS_CHECK_DIST( "Fontsize", segP1, segP2, u.t.fontSize )
			REGRESS_CHECK_INT( "Boxed", segP1, segP2, u.t.boxed )
			if ( strcmp( segP1->u.t.string, segP2->u.t.string ) != 0 ) {
				sprintf( cp, "String: Actual \"%.40s\", Expected \"%.40s\"\n",
				         segP1->u.t.string, segP2->u.t.string );
				return FALSE;
			}
			break; // u.t
		case SEG_POLY:
		case SEG_FILPOLY:
			REGRESS_CHECK_INT( "Cnt", segP1, segP2, u.p.cnt )
			for ( int ptInx = 0; ptInx < segP1->u.p.cnt; ptInx++ ) {
				REGRESS_CHECK_POS( "Pts", segP1, segP2, u.p.pts[ptInx].pt )
				REGRESS_CHECK_INT( "PtType", segP1, segP2, u.p.pts[ptInx].pt_type )
			}
			REGRESS_CHECK_POS( "Orig", segP1, segP2, u.p.orig )
			REGRESS_CHECK_ANGLE( "Angle", segP1, segP2, u.p.angle )
			break; // u.p
		// EndPts
		case SEG_UNCEP:
		case SEG_CONEP:
		// Turnout/Struct
		case SEG_PATH:
		case SEG_SPEC:
		case SEG_CUST:
		case SEG_DOFF:
		default:
			break;
		}
	}
	return TRUE;
}
