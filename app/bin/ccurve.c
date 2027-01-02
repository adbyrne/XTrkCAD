/** \file ccurve.c
 * CURVE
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

#include "ccurve.h"

//#include "cjoin.h"
#include "cstraigh.h"
#include "cundo.h"
#include "custom.h"
#include "fileio.h"
#include "form.h"
#include "cselect.h"
#include "icons.h"
#include "track.h"
#include "cbezier.h"
#include "ccornu.h"
#include "layout.h"
#include "common-ui.h"

static int log_ccurve = -1;

/*
 * STATE INFO
 */

typedef enum createState_e {NOCURVE,FIRSTEND_DEF,SECONDEND_DEF,CENTER_DEF} createState_e;

static struct {
	STATE_T state;
	createState_e create_state;
	coOrd pos0;
	coOrd pos1;
	curveData_t curveData;
	track_p trk;
	EPINX_T ep;
	BOOL_T down;
	BOOL_T lock0;
	coOrd middle;
	coOrd end0;
} Da;

static long curveMode;

static dynArr_t anchors_da;
#define anchors(N) DYNARR_N(trkSeg_t,anchors_da,N)
#define array_anchor(N) DYNARR_N(trkSeg_t,*anchor_array,N)


EXPORT int DrawArrowHeads(
        trkSeg_p sp,
        coOrd pos,
        ANGLE_T angle,
        BOOL_T bidirectional,
        wDrawColor color )
{
	coOrd p0, p1;
	DIST_T d, w;
	int inx;
	d = mainD.scale*0.25;
	w = mainD.scale/mainD.dpi*2;
	for ( inx=0; inx<5; inx++ ) {
		sp[inx].type = SEG_STRLIN;
		sp[inx].lineWidth = w;
		sp[inx].color = color;
	}
	Translate( &p0, pos, angle, d );
	Translate( &p1, pos, angle+180, bidirectional?d:(d/2.0) );
	sp[0].u.l.pos[0] = p0;
	sp[0].u.l.pos[1] = p1;
	sp[1].u.l.pos[0] = p0;
	Translate( &sp[1].u.l.pos[1], p0, angle+135, d/2.0 );
	sp[2].u.l.pos[0] = p0;
	Translate( &sp[2].u.l.pos[1], p0, angle-135, d/2.0 );
	if (bidirectional) {
		sp[3].u.l.pos[0] = p1;
		Translate( &sp[3].u.l.pos[1], p1, angle-45, d/2.0 );
		sp[4].u.l.pos[0] = p1;
		Translate( &sp[4].u.l.pos[1], p1, angle+45, d/2.0 );
	} else {
		sp[3].u.l.pos[0] = p1;
		sp[3].u.l.pos[1] = p1;
		sp[4].u.l.pos[0] = p1;
		sp[4].u.l.pos[1] = p1;
	}
	return 5;
}

EXPORT int DrawArrowHeadsArray(
        dynArr_t *anchor_array,
        coOrd pos,
        ANGLE_T angle,
        BOOL_T bidirectional,
        wDrawColor color )
{
	int i = (*anchor_array).cnt;
	DYNARR_SET(trkSeg_t,*anchor_array,i+5)
	return DrawArrowHeads(&DYNARR_N(trkSeg_t,*anchor_array,i),pos,angle,
	                      bidirectional,color);

}

static void CreateEndAnchor(coOrd p, dynArr_t * anchor_array, wBool_t lock)
{
	DIST_T d = tempD.scale*0.15;

	DYNARR_APPEND(trkSeg_t,*anchor_array,1);
	int i = (*anchor_array).cnt-1;
	array_anchor(i).type = lock?SEG_FILCRCL:SEG_CRVLIN;
	array_anchor(i).color = wDrawColorBlue;
	array_anchor(i).u.c.center = p;
	array_anchor(i).u.c.radius = d/2;
	array_anchor(i).u.c.a0 = 0.0;
	array_anchor(i).u.c.a1 = 360.0;
	array_anchor(i).lineWidth = 0;
}



EXPORT STATUS_T CreateCurve(
        wAction_t action,
        coOrd pos,
        BOOL_T track,
        wDrawColor color,
        LWIDTH_T width,
        long mode,
        dynArr_t * anchor_array,
        curveMessageProc message )
{
	track_p t;
	DIST_T d;
	ANGLE_T a, angle1, angle2;
	static coOrd p;
//	static coOrd pos0;
	int inx;

	switch ( action ) {
	case C_START:
		DYNARR_RESET(trkSeg_t,*anchor_array);
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		Da.create_state = NOCURVE;
		Da.down = FALSE;  						//Not got a valid start yet
		Da.pos0 = zero;
		Da.pos1 = zero;
		switch ( curveMode ) {
		case crvCmdFromEP1:
			if (track) {
				message(_("Drag from endpoint in direction of curve - lock to track open endpoint") );
			} else {
				message (_("Drag from endpoint in direction of curve") );
			}
			break;
		case crvCmdFromTangent:
			if (track) {
				message(_("Drag from endpoint to center - lock to track open endpoint") );
			} else {
				message(_("Drag from endpoint to center") );
			}
			break;
		case crvCmdFromCenter:
			message(_("Drag from center to endpoint") );
			break;
		case crvCmdFromChord:
			message(_("Drag from one to other end of chord") );
			break;
		default:
			if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
			LOG( log_ccurve, 1, ( "unexpected curveMode %d in CreateCurve\n", curveMode ) )
			break;
		}
		return C_CONTINUE;
	case C_DOWN:
		DYNARR_RESET(trkSeg_t, *anchor_array);
		DYNARR_SET( trkSeg_t, tempSegs_da, 8 );
		for ( inx=0; inx<8; inx++ ) {
			tempSegs(inx).color = wDrawColorBlack;
			tempSegs(inx).lineWidth = width;
		}
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		p = pos;
		BOOL_T found = FALSE;
		Da.trk = NULL;
		if (track) {
			if ((mode == crvCmdFromEP1 || mode == crvCmdFromTangent
			     || (mode == crvCmdFromChord))  &&
			    ((MyGetKeyState() & WKEY_ALT) == 0 ) == magneticSnap) {
				t = OnTrack(&p, FALSE, TRUE);
				if (t != NULL) {
					EPINX_T ep = PickUnconnectedEndPointSilent(p, t);
					if (ep != -1) {
						if (GetTrkScale(t) != (char)GetLayoutCurScale()) {
							wBeep();
							InfoMessage(_("Track is different gauge"));
							return C_CONTINUE;
						}
						Da.trk = t;
						Da.ep = ep;
						pos = GetTrkEndPos(t, ep);
						found = TRUE;
					}
				}
			}
		} else {
			t = OnTrack(&p, FALSE, FALSE);
			if (t != NULL && IsClose(FindDistance(p,pos))) {
				if (!IsTrack(t)) {
					pos = p;
					found = TRUE;
				}
			}
		}
		Da.down = TRUE;
		if (!found && !track) { SnapPos( &pos ); }
		if (mode == crvCmdFromCenter) { SnapPos( &pos ); }
		Da.lock0 = found;

		if (Da.create_state == NOCURVE) {
			Da.pos0 = pos;
		} else {
			Da.pos1 = pos;
		}

		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		switch (mode) {
		case crvCmdFromEP1:
			tempSegs(0).type = (track?SEG_STRTRK:SEG_STRLIN);
			tempSegs(0).color = color;
			tempSegs(0).lineWidth = width;
			Da.create_state = FIRSTEND_DEF;
			Da.end0 = pos;
			CreateEndAnchor(pos,anchor_array,found);
			if (Da.trk && !(MyGetKeyState() & WKEY_SHIFT)) { message(_("End locked: Drag out curve start")); }
			else if (Da.trk) { message(_("End Position locked: Drag out curve start with Shift")); }
			else { message(_("Drag along curve start") ); }
			break;
		case crvCmdFromTangent:
			tempSegs(0).type = SEG_STRLIN;
			tempSegs(0).color = color;
			Da.create_state = CENTER_DEF;
			CreateEndAnchor(pos,anchor_array,found);
			if (Da.trk && !(MyGetKeyState() & WKEY_SHIFT)) { message(_("End locked: Drag out curve center")); }
			else if (Da.trk) { message(_("End Position locked: Drag out curve start with Shift")); }
			else { message(_("Drag out curve center") ); }
			break;
		case crvCmdFromCenter:
			tempSegs(0).type = SEG_STRLIN;
			tempSegs(0).color = color;
			Da.create_state = CENTER_DEF;
			CreateEndAnchor(pos,anchor_array,FALSE);
			message(_("Drag out from center to endpoint"));
			break;
		case crvCmdFromChord:
			tempSegs(0).type = (track?SEG_STRTRK:SEG_STRLIN);
			tempSegs(0).color = color;
			tempSegs(0).lineWidth = width;
			CreateEndAnchor(pos,anchor_array,FALSE);
			Da.create_state = FIRSTEND_DEF;
			if (Da.trk && !(MyGetKeyState() & WKEY_SHIFT)) {
				message( _("End locked: Drag to other end of chord") );
			} else if (Da.trk) { message(_("End Position locked: Drag out curve start with Shift")); }
			else {
				message( _("Drag to other end of chord") );
			}
			break;
		default:
			if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
			LOG( log_ccurve, 1, ( "unexpected mode %d in CreateCurve\n", mode ) )
			break;
		}
		tempSegs(0).u.l.pos[0] = tempSegs(0).u.l.pos[1] = pos;
		return C_CONTINUE;

	case C_MOVE:
		DYNARR_RESET(trkSeg_t,*anchor_array);
		DYNARR_APPEND(trkSeg_t,*anchor_array,1);
		if (!Da.down) { return C_CONTINUE; }
		if (Da.trk && track
		    && !(MyGetKeyState() & WKEY_SHIFT)) {  //Shift inhibits direction lock
			angle1 = NormalizeAngle(GetTrkEndAngle(Da.trk, Da.ep));
			angle2 = NormalizeAngle(FindAngle(pos, Da.pos0)-angle1);
			if (mode ==crvCmdFromEP1 ) {
				if (angle2 > 90.0 && angle2 < 270.0) {
					Translate( &pos, Da.pos0, angle1, -FindDistance( Da.pos0,
					                pos )*cos(D2R(angle2)) );
				} else { pos = Da.pos0; }
			} else if ( mode == crvCmdFromChord ) {
				DIST_T dp = -FindDistance(Da.pos0, pos)*sin(D2R(angle2));
				if (DifferenceBetweenAngles(FindAngle(Da.pos0,pos),angle1)>0) {
					Translate( &pos, Da.pos0, angle1+90, dp );
				} else {
					Translate( &pos, Da.pos0, angle1-90, -dp );
				}
			} else if (mode == crvCmdFromCenter) {
				DIST_T dp = -FindDistance(Da.pos0, pos)*sin(D2R(angle2));
				if (angle2 > 90 && angle2 < 270.0) {
					Translate( &pos, Da.pos0, angle1+90.0, dp );
				} else {
					Translate( &pos, Da.pos0, angle1-90.0, dp );
				}
			} else if (mode == crvCmdFromTangent) {
				DIST_T dp = FindDistance(Da.pos0, pos)*sin(D2R(angle2));
				Translate( &pos, Da.pos0, angle1-90.0, dp );
			}
		} else if (track) { SnapPos(&pos); }
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		if (Da.trk && mode == crvCmdFromChord) {
			tempSegs(0).type = SEG_CRVTRK;
			tempSegs(0).u.c.center.x = (pos.x+Da.pos0.x)/2.0;
			tempSegs(0).u.c.center.y = (pos.y+Da.pos0.y)/2.0;
			tempSegs(0).u.c.radius = FindDistance(pos,Da.pos0)/2;
			ANGLE_T a0 = FindAngle(tempSegs(0).u.c.center,Da.pos0);
			if ( NormalizeAngle( GetTrkEndAngle(Da.trk,Da.ep) - a0 ) > 180.0 ) {
				a0 = NormalizeAngle( a0 + 180.0 );
			}
			tempSegs(0).u.c.a0 = a0;
			tempSegs(0).u.c.a1 = 180.0;
		} else { tempSegs(0).u.l.pos[1] = pos; }
		Da.pos1 = pos;

		d = FindDistance( Da.pos0, Da.pos1 );
		a = FindAngle( Da.pos0, Da.pos1 );
		switch ( mode ) {
		case crvCmdFromEP1:
			if (Da.trk) { message( _("Start Locked: Drag out curve start - Angle=%0.3f"), PutAngle(a)); }
			else { message( _("Drag out curve start - Angle=%0.3f"), PutAngle(a) ); }
			CreateEndAnchor(Da.pos0,anchor_array,Da.lock0);
			DrawArrowHeadsArray( anchor_array, pos, FindAngle(Da.pos0,Da.pos1)+90, TRUE,
			                     wDrawColorBlue );
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			break;
		case crvCmdFromTangent:
			if (Da.trk) { message( _("Tangent locked: Drag out center - Radius=%s Angle=%0.3f"), FormatDistance(d), PutAngle(a) ); }
			else { message( _("Drag out center - Radius=%s Angle=%0.3f"), FormatDistance(d), PutAngle(a) ); }
			CreateEndAnchor(Da.pos1,anchor_array,TRUE);
			DrawArrowHeadsArray( anchor_array, Da.pos0, FindAngle(Da.pos0,Da.pos1)+90, TRUE,
			                     wDrawColorBlue );
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			break;
		case crvCmdFromCenter:
			message( _("Drag to Edge: Radius=%s Angle=%0.3f"), FormatDistance(d),
			         PutAngle(a) );
			CreateEndAnchor(Da.pos0,anchor_array,Da.lock0);
			DrawArrowHeadsArray( anchor_array, Da.pos1, FindAngle(Da.pos1,Da.pos0)+90, TRUE,
			                     wDrawColorBlue );
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			break;
		case crvCmdFromChord:
			if (Da.trk) { message( _("Start locked: Drag out chord length=%s angle=%0.3f"), FormatDistance(d), PutAngle(a) ); }
			else { message( _("Drag out chord length=%s angle=%0.3f"), FormatDistance(d), PutAngle(a) ); }
			Da.middle.x = (Da.pos1.x+Da.pos0.x)/2.0;
			Da.middle.y = (Da.pos1.y+Da.pos0.y)/2.0;
			if (track && Da.trk) {
				ANGLE_T ea = GetTrkEndAngle(Da.trk,Da.ep);
				Translate(&Da.middle,Da.middle,ea,FindDistance(Da.middle,Da.pos0));
			}
			CreateEndAnchor(Da.pos0,anchor_array,TRUE);
			CreateEndAnchor(Da.pos1,anchor_array,FALSE);
			if (!track || !Da.trk) {
				DrawArrowHeadsArray( anchor_array, Da.middle, FindAngle(Da.pos0,Da.pos1)+90,
				                     TRUE, wDrawColorBlue );
			}
			break;
		default:
			if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
			LOG( log_ccurve, 1, ( "unexpected mode %d in CreateCurve\n", mode ) )
			break;
		}
		return C_CONTINUE;
	case C_UP:
		/* Note - no anchor reset - assumes run after Down/Move */
		if (!Da.down) { return C_CONTINUE; }
		if (Da.trk) {
			angle1 = NormalizeAngle(GetTrkEndAngle(Da.trk, Da.ep));
			angle2 = NormalizeAngle(FindAngle(pos, Da.pos0)-angle1);
			if (mode == crvCmdFromEP1) {
				if (angle2 > 90.0 && angle2 < 270.0) {
					Translate( &pos, Da.pos0, angle1, -FindDistance( Da.pos0,
					                pos )*cos(D2R(angle2)) );
					Da.pos1 = pos;
				} else {
					ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(0.0) );
					return C_TERMINATE;
				}
			} else  if (mode == crvCmdFromTangent) {
				DIST_T dp = FindDistance(Da.pos0, pos)*sin(D2R(angle2));
				Translate( &pos, Da.pos0, angle1-90.0, dp );
				Da.pos1 = pos;
			} else {
				DIST_T dp = -FindDistance(Da.pos0, pos)*sin(D2R(angle2));
				if (angle2 > 180.0) {
					Translate( &pos, Da.pos0, angle1+90.0, dp );
				} else {
					Translate( &pos, Da.pos0, angle1-90.0, dp );
				}
				Da.pos1 = pos;
			}
			if (FindDistance(Da.pos0,Da.pos1)<minLength) {
				ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(FindDistance(Da.pos0,
				                Da.pos1)) );
				return C_TERMINATE;
			}
		}
		switch (mode) {
		case crvCmdFromEP1:
		case crvCmdFromTangent:
		case crvCmdFromCenter:
		case crvCmdFromChord:
			for (int i=0; i<(*anchor_array).cnt; i++) {
				DYNARR_N(trkSeg_t,*anchor_array,i).color = drawColorRed;
			}
			break;
		default:
			if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
			LOG( log_ccurve, 1, ( "unexpected mode %d in CreateCurve\n", mode ) )
			break;
		}
		//message( _("Drag on Red arrows to adjust curve") );
		return C_CONTINUE;

	default:
		return C_CONTINUE;

	}
}

static DIST_T desired_radius = 0.0;
static BOOL_T infoSubst = FALSE;

static paramFloatRange_t r_0_10000 = { 0.0, 100000.0 };
static paramData_t curvePLs[] = {
#define curveRadPD (curvePLs[0])
#define curveRadI 0
	{	PD_FLOAT, &desired_radius, "fixedradius", PDO_DIM, &r_0_10000, N_("Desired Radius") }
};
static paramGroup_t curvePG = { "curvefixed", PGO_FULLDIALOGFROMBUILDER, curvePLs, COUNT( curvePLs ) };

static STATUS_T CmdCurve( wAction_t action, coOrd pos )
{
	track_p t;
	DIST_T d;
	static int segCnt;
	STATUS_T rc = C_CONTINUE;
	static BOOL_T lock;
	static coOrd movePos;

	switch (action) {

	case C_START:
		lock = FALSE;
		curveMode = VP2L(commandContext);
		Da.state = -1;
		Da.pos0 = pos;
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		segCnt = 0;
		DYNARR_RESET(trkSeg_t,anchors_da);
		if (curvePLs[0].control==NULL) {
			FormCreateControls(&curvePG);
		}
		SetAllTrackSelect(FALSE);
		return CreateCurve( action, pos, TRUE, wDrawColorBlack, 0, curveMode,
		                    &anchors_da, InfoMessage );

	case C_DOWN:
		if (Da.state == -1) {
			if (lock) { pos = movePos; }
			Da.pos0 = Da.pos1 = pos;
			Da.state = 0;
			STATUS_T rcode = CreateCurve( action, pos, TRUE, wDrawColorBlack, 0, curveMode,
			                              &anchors_da, InfoMessage );
			segCnt = tempSegs_da.cnt ;
			if (!Da.down) { Da.state = -1; }
			return rcode;
			//Da.pos0 = pos;
		}
		if (infoSubst) {
			sprintf(message, "desired_radius-%s", curScaleName);
			wPrefSetFloat("misc", message, desired_radius);
			InfoDefaultControls();
		}
		infoSubst = FALSE;
		//This is where the user could adjust - if we allow that?
		DYNARR_SET( trkSeg_t, tempSegs_da, segCnt );
		return C_CONTINUE;


	case wActionMove:
		lock = FALSE;
		if ((Da.state<0) && (curveMode != crvCmdFromCenter)) {
			DYNARR_RESET(trkSeg_t,anchors_da);
			if (((MyGetKeyState() & WKEY_ALT)==0) == magneticSnap) {
				t=OnTrack(&pos,FALSE,TRUE);
				if (t != NULL) {
					if (GetTrkGauge(t) == GetScaleTrackGauge(GetLayoutCurScale())) {
						EPINX_T ep = PickUnconnectedEndPointSilent(pos, t);
						if (ep != -1) {
							pos = GetTrkEndPos(t, ep);
							CreateEndAnchor(pos,&anchors_da,FALSE);
							lock = TRUE;
							movePos = pos;
						}
					}
				}
			}
			if (!lock && SnapPos(&pos)) {
				CreateEndAnchor(pos,&anchors_da,FALSE);
				lock = TRUE;
				movePos = pos;
			}
		}
		return C_CONTINUE;

	case C_MOVE:
		if (Da.state<0) { return C_CONTINUE; }
		if ( Da.state == 0 ) {
			Da.pos1 = pos;
			rc = CreateCurve( action, pos, TRUE, wDrawColorBlack, 0, curveMode, &anchors_da,
			                  InfoMessage );
			segCnt = tempSegs_da.cnt ;
		} else {
			DYNARR_RESET(trkSeg_t,anchors_da);
			// SnapPos( &pos );
			DYNARR_SET( trkSeg_t, tempSegs_da, segCnt );
			if (Da.trk) { PlotCurve( curveMode, Da.pos0, Da.pos1, pos, &Da.curveData, FALSE, desired_radius ); }
			else { PlotCurve( curveMode, Da.pos0, Da.pos1, pos, &Da.curveData, TRUE, desired_radius ); }
			if (Da.curveData.type == curveTypeStraight) {
				DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
				tempSegs(0).type = SEG_STRTRK;
				tempSegs(0).u.l.pos[0] = Da.pos0;
				tempSegs(0).u.l.pos[1] = Da.curveData.pos1;
				segCnt = 1;
				InfoMessage( _("Straight Track: Length=%s Angle=%0.3f"),
				             FormatDistance(FindDistance( Da.pos0, Da.curveData.pos1 )),
				             PutAngle(FindAngle( Da.pos0, Da.curveData.pos1 )) );
				DrawArrowHeadsArray(&anchors_da,Da.curveData.pos1,FindAngle(Da.pos0,
				                    Da.curveData.pos1)+90,TRUE,wDrawColorRed);
			} else if (Da.curveData.type == curveTypeNone) {
				DYNARR_RESET( trkSeg_t, tempSegs_da );
				segCnt = 0;
				InfoMessage( _("Back") );
			} else if (Da.curveData.type == curveTypeCurve) {
				DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
				tempSegs(0).type = SEG_CRVTRK;
				tempSegs(0).u.c.center = Da.curveData.curvePos;
				tempSegs(0).u.c.radius = Da.curveData.curveRadius;
				tempSegs(0).u.c.a0 = Da.curveData.a0;
				tempSegs(0).u.c.a1 = Da.curveData.a1;
				segCnt = 1;

				d = D2R(Da.curveData.a1);

				if (d < 0.0) {
					d = 2*M_PI+d;
				}
				if ( d*Da.curveData.curveRadius > mapD.size.x+mapD.size.y ) {
					ErrorMessage( MSG_CURVE_TOO_LARGE );
					DYNARR_RESET( trkSeg_t, tempSegs_da );
					Da.curveData.type = curveTypeNone;
					return C_CONTINUE;
				}
				InfoMessage( _("Curved Track: Radius=%s Angle=%0.3f Length=%s"),
				             FormatDistance(Da.curveData.curveRadius), Da.curveData.a1,
				             FormatDistance(Da.curveData.curveRadius*d) );
				coOrd pos1;
				Translate(&pos1,Da.curveData.curvePos,Da.curveData.a0+Da.curveData.a1,
				          Da.curveData.curveRadius);
				if (curveMode == crvCmdFromEP1 || curveMode == crvCmdFromChord) {
					DrawArrowHeadsArray(&anchors_da,pos,FindAngle(Da.curveData.curvePos,pos),TRUE,
					                    wDrawColorRed);
				} else if (curveMode == crvCmdFromTangent || curveMode == crvCmdFromCenter) {
					if (Da.curveData.curveRadius == desired_radius) {
						CreateEndAnchor(Da.curveData.pos2,&anchors_da,TRUE);
					} else {
						CreateEndAnchor(Da.curveData.pos2,&anchors_da,FALSE);
					}
					DrawArrowHeadsArray(&anchors_da,Da.curveData.pos2,
					                    FindAngle(Da.curveData.curvePos,Da.curveData.pos2)+90,TRUE,wDrawColorRed);
				}
				if (Da.curveData.curveRadius == desired_radius) {
					CreateEndAnchor(Da.curveData.curvePos,&anchors_da,TRUE);
				} else {
					CreateEndAnchor(Da.curveData.curvePos,&anchors_da,FALSE);
				}
			}
		}
		return rc;
	case C_TEXT:
		if ( Da.state == 0 ) {
			return CreateCurve( action, pos, TRUE, wDrawColorBlack, 0, curveMode,
			                    &anchors_da, InfoMessage );
		}
		__attribute__((fallthrough));
	case C_UP:
		if (Da.state<0) { return C_CONTINUE; }
		if (Da.state == 0 && ((curveMode != crvCmdFromChord)
		                      || (curveMode == crvCmdFromChord && !Da.trk))) {
			d = FindDistance(Da.pos0,Da.pos1);
			if (d<minLength) {
				ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(fabs(minLength-d)) );
				return C_TERMINATE;
			}
			Da.state = 1;
			CreateCurve( action, pos, TRUE, wDrawColorBlack, 0, curveMode, &anchors_da,
			             InfoMessage );
			DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
			segCnt = tempSegs_da.cnt;

			sprintf(message, "desired_radius-%s", curScaleName);
			wPrefGetFloat("misc", message, &desired_radius, desired_radius);
			InfoSetControls(mainW, curvePG.nameStr);
			infoSubst = TRUE;
			curveRadPD.option |= PDO_NORECORD;
			FormLoadControls(&curvePG);
			FormGroupRecord(&curvePG);
			return C_CONTINUE;
		} else if ((curveMode == crvCmdFromChord && Da.state == 0 && Da.trk)) {
			d = FindDistance(Da.pos0,Da.pos1);
			if (d<minLength) {
				ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(fabs(minLength-d)) );
				return C_TERMINATE;
			}
			PlotCurve( curveMode, Da.pos0, Da.pos1, Da.middle, &Da.curveData, TRUE,
			           desired_radius );
		}
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		segCnt = 0;
		Da.state = -1;
		DYNARR_RESET(trkSeg_t,anchors_da);          // No More anchors for this one
		if (Da.curveData.type == curveTypeStraight) {
			d = FindDistance( Da.pos0, Da.curveData.pos1 );
			if (d < minLength) {
				ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(fabs(minLength-d)) );
				return C_TERMINATE;
			}
			UndoStart( _("Create Straight Track"), "newCurve - straight" );
			t = NewStraightTrack( Da.pos0, Da.curveData.pos1 );
			if (Da.trk && !(MyGetKeyState() & WKEY_SHIFT)) {
				EPINX_T ep = PickUnconnectedEndPoint(Da.pos0, t);
				if (ep != -1) { ConnectTracks(Da.trk, Da.ep, t, ep); }
			}
			UndoEnd();
		} else if (Da.curveData.type == curveTypeCurve) {
			d = Da.curveData.curveRadius * Da.curveData.a1 *2.0*M_PI/360.0;
			if (d < minLength) {
				ErrorMessage( MSG_TRK_TOO_SHORT, _("Curved "), PutDim(fabs(minLength-d)) );
				return C_TERMINATE;
			}

			UndoStart( _("Create Curved Track"), "newCurve - curve" );
			t = NewCurvedTrack( Da.curveData.curvePos, Da.curveData.curveRadius,
			                    Da.curveData.a0, Da.curveData.a1, 0 );
			if (Da.trk && !(MyGetKeyState() & WKEY_SHIFT)) {
				EPINX_T ep = PickUnconnectedEndPoint(Da.pos0, t);
				if (ep != -1) { ConnectTracks(Da.trk, Da.ep, t, ep); }
			}
			UndoEnd();
		} else {
			return C_ERROR;
		}
		DrawNewTrack( t );
		return C_TERMINATE;

	case C_REDRAW:
		if ( Da.state >= 0 ) {
			DrawSegsDA( &tempD, NULL, zero, 0.0, &tempSegs_da, trackGauge, wDrawColorBlack,
			            0 );
		}
		DrawSegsDA( &tempD, NULL, zero, 0.0, &anchors_da, trackGauge, wDrawColorBlack,
		            0 );
		return C_CONTINUE;

	case C_CANCEL:
		if (Da.state == 1) {
			Da.trk = NULL;
		}
		DYNARR_RESET(trkSeg_t,anchors_da);
		DYNARR_RESET(trkSeg_t,tempSegs_da);
		Da.state = -1;
		segCnt = 0;
		return C_CONTINUE;

	default:
		if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
		LOG( log_ccurve, 1, ( "unexpected action %d in CmdCurve\n", action ) )
		break;
	}

	return C_CONTINUE;

}



static DIST_T circleRadius = 18.0;
struct helixData_s {
	long turns;
	ANGLE_T angSep;
	DIST_T elev;
	DIST_T radius;
	DIST_T grade;
	DIST_T vertSep;
};
struct helixData_s helixDataCur = { 5, 0.0, 0.0, 18.0, 0.0, 0.0 };
struct helixData_s helixDataOld = { 5, 0.0, 0.0, 18.0, 0.0, 0.0 };

static DIST_T origVertSep = 0.0;
static wControl_p helixW;
#define H_ELEV			(0)
#define H_RADIUS		(1)
#define H_TURNS			(2)
#define H_ANGSEP		(3)
#define H_GRADE			(4)
#define H_VERTSEP		(5)
static int h_orders[7];
static int h_clock;

EXPORT long circleMode;

static wBool_t ComputeHelix( paramGroup_cp, int, void * );

static paramFloatRange_t r0_360 = { 0, 360 };
static paramFloatRange_t r0_1000000 = { 0, 1000000 };
static paramIntegerRange_t i1_1000000 = { 1, 1000000 };
static paramFloatRange_t r1_10000 = { 1, 10000 };
static paramFloatRange_t r0_100= { 0, 100 };

static paramData_t helixPLs[] = {
	{ PD_FLOAT, &helixDataCur.elev, "elev", PDO_DIM, &r0_1000000, N_("Elevation Difference") },
	{ PD_FLOAT, &helixDataCur.radius, "radius", PDO_DIM, &r1_10000, N_("Radius") },
	{ PD_LONG, &helixDataCur.turns, "turns", 0, &i1_1000000, N_("Turns") },
	{ PD_FLOAT, &helixDataCur.angSep, "angSep", 0, &r0_360, N_("Angular Separation") },
	{ PD_FLOAT, &helixDataCur.grade, "grade", 0, &r0_100, N_("Grade") },
	{ PD_FLOAT, &helixDataCur.vertSep, "vertSep", PDO_DIM, &r0_1000000, N_("Vertical Separation") },
#define I_HELIXMSG		(6)
	{ PD_MESSAGE, N_("Total Length"), NULL, PDO_DLGRESETMARGIN, I2VP(200) }
};
static paramGroup_t helixPG = { "helix", PGO_PREFMISCGROUP|PGO_LAYOUT_CLOSE/*|PGO_FULLDIALOGFROMBUILDER*/, helixPLs, COUNT( helixPLs ) };

static paramData_t circleRadiusPLs[] = {
	{ PD_FLOAT, &circleRadius, "circleradius", PDO_DIM, &r1_10000 }
};
static paramGroup_t circleRadiusPG = { "circle", PGO_FULLDIALOGFROMBUILDER, circleRadiusPLs, COUNT( circleRadiusPLs ) };


static wBool_t ComputeHelix(
        paramGroup_cp pg,
        int h_inx,
        void * data )
{
	DIST_T totTurns;
	DIST_T length;
	long updates = 0;
	if ( h_inx < 0 || h_inx >= COUNT( h_orders ) ) {
		return TRUE;
	}
	FormFetchData( &helixPG );
	totTurns = helixDataCur.turns + helixDataCur.angSep/360.0;
	length = totTurns * helixDataCur.radius * (2 * M_PI);
	h_orders[h_inx] = ++h_clock;
	switch ( h_inx ) {
	case H_ELEV:
		if (h_orders[H_TURNS]<h_orders[H_VERTSEP] &&
		    origVertSep > 0.0) {
			helixDataCur.turns = (int)floor(helixDataCur.elev/origVertSep -
			                                helixDataCur.angSep/360.0);
			totTurns = helixDataCur.turns + helixDataCur.angSep/360.0;
			updates |= (1<<H_TURNS);
		}
		if (totTurns > 0) {
			helixDataCur.vertSep = helixDataCur.elev/totTurns;
			updates |= (1<<H_VERTSEP);
		}
		break;
	case H_TURNS:
	case H_ANGSEP:
		helixDataCur.vertSep = helixDataCur.elev/totTurns;
		updates |= (1<<H_VERTSEP);
		break;
	case H_VERTSEP:
		if (helixDataCur.vertSep > 0.0) {
			origVertSep = helixDataCur.vertSep;
			helixDataCur.turns = (int)floor(helixDataCur.elev/origVertSep -
			                                helixDataCur.angSep/360.0);
			updates |= (1<<H_TURNS);
			totTurns = helixDataCur.turns + helixDataCur.angSep/360.0;
			if (totTurns > 0) {
				helixDataCur.vertSep = helixDataCur.elev/totTurns;
				updates |= (1<<H_VERTSEP);
			}
		}
		break;
	case H_GRADE:
	case H_RADIUS:
		break;
	default:
		if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
		LOG( log_ccurve, 1, ( "unexpected h_inx %d in ComputeHelix\n", h_inx ) )
		break;
	}
	if ( totTurns > 0.0 ) {
		if ( h_orders[H_RADIUS]>=h_orders[H_GRADE] ||
		     (helixDataCur.grade==0.0 && totTurns>0 && helixDataCur.radius>0) ) {
			if ( helixDataCur.radius > 0.0 ) {
				helixDataCur.grade = helixDataCur.elev/(totTurns*helixDataCur.radius*
				                                        (2*M_PI))*100.0;
				updates |= (1<<H_GRADE);
			}
		} else {
			if( helixDataCur.grade > 0.0 ) {
				helixDataCur.radius = helixDataCur.elev/(totTurns*(helixDataCur.grade/100.0)
				                      *2.0*M_PI);
				updates |= (1<<H_RADIUS);
			}
		}
	}
	length = totTurns * helixDataCur.radius * (2 * M_PI);
	for ( h_inx=0; updates; h_inx++,updates>>=1 ) {
		if ( (updates&1) ) {
			FormLoadSingleControl( &helixPG, h_inx );
		}
	}
	if (length > 0.0) {
		sprintf( message, _("Total Length  %s"), FormatDistance(length) );
	} else {
		strcpy( message, "                           " );
	}
	FormLoadMessage( &helixPG, I_HELIXMSG, message );
	return TRUE;
}


static void ChangeHelixW( long changes )
{
	if ( (changes & CHANGE_UNITS) &&
	     helixW != NULL &&
	     wWinIsVisible(helixW) ) {
		FormLoadControls( &helixPG );
		ComputeHelix( NULL, 6, NULL );
	}
}




static STATUS_T CmdCircleCommon( wAction_t action, coOrd pos, BOOL_T helix )
{
	track_p t;
	static coOrd pos0;

	switch (action) {

	case C_START:
		if (helix) {
			if (helixW == NULL) {
				helixW = FormCreateDialog(&helixPG, MakeWindowTitle(_("Helix")),
				                          NULL, NULL,
				                          _("Cancel"), FormCancel_Current,
				                          TRUE, 0, ComputeHelix);
			}
			helixDataCur = helixDataOld;
			FormLoadControls(&helixPG);
			FormGroupRecord(&helixPG);
			ComputeHelix(NULL, 6, NULL);
			wShow(helixW);
			memset(h_orders, 0, sizeof h_orders);
			h_clock = 0;
		} else {
			FormLoadControls(&circleRadiusPG);
			FormGroupRecord(&circleRadiusPG);
			switch (circleMode) {
			case circleCmdFixedRadius:
				InfoSetControls(mainW, circleRadiusPG.nameStr);
				break;
			case circleCmdFromTangent:
				InfoDefaultControls();
				InfoMessage(_("Click on Circle Edge"));
				break;
			case circleCmdFromCenter:
				InfoDefaultControls();
				InfoMessage(_("Click on Circle Center"));
				break;
			default:
				if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
				LOG( log_ccurve, 1, ( "unexpected circleMode %d in CmdCircleCommon\n",
				                      circleMode ) )
				break;
			}
		}
		SetAllTrackSelect( FALSE );
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		return C_CONTINUE;

	case C_DOWN:
		if (helix) {
			if (helixDataCur.radius <= 0.0) {
				ErrorMessage(MSG_RADIUS_GTR_0);
				return C_ERROR;
			}
			if (helixDataCur.turns <= 0) {
				ErrorMessage(MSG_HELIX_TURNS_GTR_0);
				return C_ERROR;
			}
			FormFetchData(&helixPG);
			helixDataOld = helixDataCur;
		} else {
			FormFetchData(&circleRadiusPG);
			switch (circleMode) {
			case circleCmdFixedRadius:
				if (circleRadius <= 0.0) {
					ErrorMessage(MSG_RADIUS_GTR_0);
					return C_ERROR;
				}
				break;
			case circleCmdFromTangent:
				InfoDefaultControls();
				InfoMessage(_("Drag to Center"));
				break;
			case circleCmdFromCenter:
				InfoDefaultControls();
				InfoMessage(_("Drag to Edge"));
				break;
			default:
				if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
				LOG( log_ccurve, 1, ( "unexpected circleMode %d in CmdCircleCommon\n",
				                      circleMode ) )
				break;
			}
		}
		SnapPos(&pos);
		// A click without a drag puts the helix here
		DYNARR_SET(trkSeg_t, tempSegs_da, 1);
		tempSegs(0).type = SEG_CRVTRK;
		tempSegs(0).u.c.center = pos;
		DYNARR_RESET(trkSeg_t, tempSegs_da);
		pos0 = pos;
		return C_CONTINUE;

	case C_MOVE:
		SnapPos(&pos);
		DYNARR_SET( trkSeg_t, tempSegs_da, 1 );
		tempSegs(0).type = SEG_CRVTRK;
		tempSegs(0).u.c.center = pos;
		if (!helix) {
			switch (circleMode) {
			case circleCmdFixedRadius:
				break;
			case circleCmdFromCenter:
				tempSegs(0).u.c.center = pos0;
				circleRadius = FindDistance(tempSegs(0).u.c.center, pos);
				InfoMessage(_("Radius=%s"), FormatDistance(circleRadius));
				break;
			case circleCmdFromTangent:
				circleRadius = FindDistance(tempSegs(0).u.c.center, pos0);
				InfoMessage(_("Radius=%s"), FormatDistance(circleRadius));
				break;
			default:
				if ( log_ccurve < 0 ) { log_ccurve = LogFindIndex( "ccurve" ); }
				LOG( log_ccurve, 1, ( "unexpected circleMode %d in CmdCircleCommon\n",
				                      circleMode ) )
				break;
			}
		}
		tempSegs(0).color = wDrawColorBlack;
		tempSegs(0).lineWidth = 0;
		tempSegs(0).u.c.radius = helix ? helixDataCur.radius : circleRadius;
		tempSegs(0).u.c.a0 = 0.0;
		tempSegs(0).u.c.a1 = 360.0;
		return C_CONTINUE;

	case C_UP:
		if (helix) {
			if (helixDataCur.radius > mapD.size.x || helixDataCur.radius > mapD.size.y) {
				ErrorMessage(MSG_RADIUS_TOO_BIG);
				return C_ERROR;
			}
			if (helixDataCur.radius > 10000) {
				ErrorMessage(MSG_RADIUS_GTR_10000);
				return C_ERROR;
			}
			UndoStart(_("Create Helix Track"), "newHelix");
			t = NewCurvedTrack(tempSegs(0).u.c.center, helixDataCur.radius, 0.0, 0.0,
			                   helixDataCur.turns);
		} else {
			if (circleRadius > mapD.size.x || circleRadius > mapD.size.y) {
				ErrorMessage(MSG_RADIUS_TOO_BIG);
				return C_ERROR;
			}
			if (circleRadius <= 0) {
				ErrorMessage(MSG_RADIUS_GTR_0);
				return C_ERROR;
			}
			if ((circleRadius > 100000) || (helixDataCur.radius > 10000)) {
				ErrorMessage(MSG_RADIUS_GTR_10000);
				return C_ERROR;
			}
			UndoStart(_("Create Circle Track"), "newCircle");
			t = NewCurvedTrack(tempSegs(0).u.c.center, circleRadius, 0.0, 0.0, 0);
		}
		UndoEnd();
		DrawNewTrack(t);
		if (helix) {
			wHide( helixW );
		} else {
			InfoDefaultControls();
		}
		DYNARR_RESET( trkSeg_t, tempSegs_da );
		return C_TERMINATE;

	case C_REDRAW:
		DrawSegsDA( &tempD, NULL, zero, 0.0, &tempSegs_da, trackGauge, wDrawColorBlack,
		            0 );
		return C_CONTINUE;

	case C_CANCEL:
		if (helix) {
			wHide( helixW );
		} else {
			InfoDefaultControls();
		}
		return C_CONTINUE;

	default:
		return C_CONTINUE;
	}
}


static STATUS_T CmdCircle( wAction_t action, coOrd pos )
{
	if ( action == C_START ) {
		circleMode = VP2L(commandContext);
	}
	return CmdCircleCommon( action, pos, FALSE );
}


static STATUS_T CmdHelix( wAction_t action, coOrd pos )
{
	return CmdCircleCommon( action, pos, TRUE );
}



EXPORT void InitCmdCurve( wMenu_p menu )
{
	ButtonGroupBegin( _("Curve Track"), "cmdCurveSetCmd", _("Curve Tracks") );
	AddMenuButton( menu, CmdCurve, "cmdCurveEndPt", _("Curve from End-Pt"),
	               CreateToolbarIconFromResource( "curved-end.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_CURVE1, I2VP(0) );
	AddMenuButton( menu, CmdCurve, "cmdCurveTangent", _("Curve from Tangent"),
	               CreateToolbarIconFromResource( "curved-tangent.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_CURVE2, I2VP(1) );
	AddMenuButton( menu, CmdCurve, "cmdCurveCenter", _("Curve from Center"),
	               CreateToolbarIconFromResource( "curved-middle.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_CURVE3, I2VP(2) );
	AddMenuButton( menu, CmdCurve, "cmdCurveChord", _("Curve from Chord"),
	               CreateToolbarIconFromResource( "curved-chord.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_CURVE4, I2VP(3) );
	AddMenuButton( menu, CmdBezCurve, "cmdBezier", _("Bezier Curve"),
	               CreateToolbarIconFromResource( "bezier-track.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_BEZIER, I2VP(bezCmdCreateTrack) );
	AddMenuButton( menu, CmdCornu, "cmdCornu", _("Cornu Curve"),
	               CreateToolbarIconFromResource( "cornu.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2|IC_WANT_MOVE, ACCL_CORNU, I2VP(cornuCmdCreateTrack));
	ButtonGroupEnd();

	ButtonGroupBegin( _("Circle Track"), "cmdCircleSetCmd", _("Circle Tracks") );
	AddMenuButton( menu, CmdCircle, "cmdCircleFixedRadius",
	               _("Fixed Radius Circle"), CreateToolbarIconFromResource( "circle.png"),
	               LEVEL0_50,
	               IC_STICKY|IC_POPUP2, ACCL_CIRCLE1, I2VP(0) );
	AddMenuButton( menu, CmdCircle, "cmdCircleTangent", _("Circle from Tangent"),
	               CreateToolbarIconFromResource( "circle-tangent.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2, ACCL_CIRCLE2, I2VP(1) );
	AddMenuButton( menu, CmdCircle, "cmdCircleCenter", _("Circle from Center"),
	               CreateToolbarIconFromResource( "circle-center.png"), LEVEL0_50,
	               IC_STICKY|IC_POPUP2, ACCL_CIRCLE3, I2VP(2) );
	ButtonGroupEnd();

	FormRegister( &circleRadiusPG );
	FormCreateControls( &circleRadiusPG);

	FormRegister(&curvePG);

}

/**
* Append the helix command to the pulldown menu. The helix doesn't use an icon, so it is only
* available through the pulldown
*
* \param menu IN pulldown menu
*/

void InitCmdHelix(wMenu_p menu)
{
	AddMenuButton(menu, CmdHelix, "cmdHelix", _("Helix"), NULL, LEVEL0_50,
	              IC_STICKY|IC_INITNOTSTICKY|IC_POPUP2, ACCL_HELIX, NULL);
	FormRegister(&helixPG);
	RegisterChangeNotification(ChangeHelixW);
}
