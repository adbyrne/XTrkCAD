/* file menu.c
 * Main routine and initialization for the application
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

#include "menu.h"
#include "common.h"
#include "compound.h"
#include "cselect.h"
#include "cundo.h"
#include "custom.h"
#include "draw.h"
#include "fileio.h"
#include "form.h"
#include "icons.h"
#include "layout.h"
#include "mapwindow.h"
#include "paths.h"
#include "problemrep.h"
#include "reports.h"
#include "smalldlg.h"
#include "common-ui.h"
#include "ctrain.h"
#include "include/dlayergroupui.h"
#include "include/dmanagenotesui.h"
#include "include/dprintexportfilter.h"
#include "include/dselectlayers.h"

#include "toolbar.h"
#include "wlib.h"

static paramGroup_t menuPG;
static paramData_t menuPLs[101] = {
	{PD_LONG, NULL, "toolbarset", PDO_NOPREF, .group = &menuPG },
	{PD_LONG, &curTurnoutEp, "cur-turnout-ep", .group = &menuPG}
};
static paramGroup_t menuPG = { "misc", PGO_RECORD, menuPLs, 2 };

static void InitCmdExport( void );

EXPORT wMenu_p demoM;
EXPORT wMenu_p popup1M, popup2M;
static wMenu_p popup1aM, popup2aM;
static wMenu_p popup1mM, popup2mM;
wControl_p undoB;
wControl_p redoB;
wControl_p zoomUpB;
wControl_p zoomDownB;
wControl_p zoomExtentsB;
wControl_p mapShowB;
static wControl_p magnetsB;
EXPORT wControl_p mapShowMI;
static wMenuToggle_p magnetsMI;
wControl_p fileList_ml;
static wControl_p recentFilesM;
EXPORT wMenuToggle_p snapGridEnableMI;
EXPORT wMenuToggle_p snapGridShowMI;

static int cmdGroup;
static void HandleCmdGroupChange(int currentGroup);
static wMenu_p buttonGroupPopupM = NULL;

/** @logcmd @showrefby `menu=n` `menu.c` */
static int log_menu;
/*--------------------------------------------------------------------*/
typedef struct {
	char * label;
	wMenu_p menu;
} menuTrace_t, *menuTrace_p;
static dynArr_t menuTrace_da;
#define menuTrace(N) DYNARR_N( menuTrace_t, menuTrace_da, N )

static void DoMenuTrace(wMenu_p menu, const char * label, void * data)
{
	if (recordF) {
		RecordPrintf("MOUSE 1 %0.3f %0.3f\n", oldMarker.x, oldMarker.y);
		RecordPrintf("MENU %0.3f %0.3f \"%s\" \"%s\"\n", oldMarker.x,
		             oldMarker.y, (char*) data, label);
	}
}

EXPORT wMenu_p MenuRegister(const char * label)
{
	wMenu_p m;
	menuTrace_p mt;
	m = wMenuPopupCreate(mainW, label);
	DYNARR_APPEND(menuTrace_t, menuTrace_da, 10);
	mt = &menuTrace(menuTrace_da.cnt - 1);
	mt->label = strdup(label);
	mt->menu = m;
	wMenuSetTraceCallBack(m, DoMenuTrace, strdup(label));
	return m;
}

static void MenuPlayback(char * line)
{
	char * menuName, *itemName;
	coOrd pos;
	menuTrace_p mt;

	if (!GetArgs(line, "pqq", &pos, &menuName, &itemName)) {
		return;
	}
	for (mt = &menuTrace(0); mt < &menuTrace(menuTrace_da.cnt); mt++) {
		if (strcmp(mt->label, menuName) == 0) {
			MovePlaybackCursor(&mainD, pos, FALSE, NULL);
			oldMarker = cmdMenuPos = pos;
			wMenuAction(mt->menu, _(itemName));
			return;
		}
	}
	CHECKMSG( FALSE, ("menuPlayback: %s not found", menuName) );
}



/*****************************************************************************
 *
 * ELEVATION HELPERS
 *
 */


static wControl_p addElevW;
#define addElevF (wFloat_p)addElevPD.control
static DIST_T addElevValueV;
static void DoAddElev(const void * unused);

static paramFloatRange_t rn1000_1000 = { -1000.0, 1000.0 };
static paramData_t addElevPLs[] = { {
		PD_FLOAT, &addElevValueV, "value",
		PDO_NOPREF|PDO_DIM, &rn1000_1000, N_("Raise/lower by:"),
	}
};
static paramGroup_t addElevPG = { "addElev", PGO_LAYOUT_CLOSE, addElevPLs, COUNT( addElevPLs ) };

static void DoAddElev(const void * unused)
{
	FormFetchData(&addElevPG);
	AddElevations(addElevValueV);
	wHide(addElevW);
}

static void ShowAddElevations(void * unused)
{
	if (selectedTrackCount <= 0) {
		ErrorMessage(MSG_NO_SELECTED_TRK);
		return;
	}
	if (addElevW == NULL)
		addElevW = FormCreateDialog(&addElevPG,
		                            MakeWindowTitle(_("Raise/Lower Elevations")),
		                            _("Ok"), DoAddElev,
		                            _("Cancel"), FormCancel_Current, FALSE, 0, NULL);
	wShow(addElevW);
}

/*****************************************************************************
 *
 * MOVE/ROTATE/INDEX HELPERS
 *
 */


static wControl_p rotateW;
static wControl_p indexW;
static wControl_p moveW;
static double rotateValue;
static char trackIndex[STR_LONG_SIZE];
static coOrd moveValue;
static rotateDialogCallBack_t rotateDialogCallBack;
static indexDialogCallBack_t indexDialogCallBack;
static moveDialogCallBack_t moveDialogCallBack;

static void RotateEnterOk(const void * unused);

static paramFloatRange_t rn360_360 = { -360.0, 360.0, 20 };
static paramGroup_t rotatePG;
static paramData_t rotatePLs[] = { { PD_FLOAT, &rotateValue, "rotate", PDO_NOPREF|PDO_ANGLE|PDO_NORECORD, &rn360_360, N_("Angle:"), .group = &rotatePG } };
static paramGroup_t rotatePG = { "rotate", 0, rotatePLs, COUNT( rotatePLs ) };

static void IndexEnterOk(const void * unused);

static paramGroup_t indexPG;
static paramData_t indexPLs[] = {
	{ PD_STRING, &trackIndex, "select",	PDO_NOPREF|PDO_NORECORD|PDO_STRINGLIMITLENGTH, I2VP(20), N_("Indexes:"), 0, 0, sizeof(trackIndex), .group=&indexPG }
};
static paramGroup_t indexPG = { "index", 0, indexPLs, COUNT( indexPLs ) };

static paramFloatRange_t r_1000_1000 = { -1000.0, 1000.0, 20 };
static void MoveEnterOk(const void * unused);

static paramGroup_t movePG;
static paramData_t movePLs[] = {
	{ PD_FLOAT, &moveValue.x, "moveX", PDO_NOPREF|PDO_DIM|PDO_NORECORD, &r_1000_1000, N_("Move X:"), .group=&movePG},
	{ PD_FLOAT, &moveValue.y, "moveY", PDO_NOPREF|PDO_DIM|PDO_NORECORD, &r_1000_1000, N_("Move Y:"), .group=&movePG}
};
static paramGroup_t movePG = { "move", 0, movePLs, COUNT( movePLs ) };

static void StartRotateDialog(void * funcVP)
{
	rotateDialogCallBack_t func = funcVP;
	if (rotateW == NULL)
		rotateW = FormCreateDialog(&rotatePG, MakeWindowTitle(_("Rotate")),
		                           _("Ok"), RotateEnterOk,
		                           _("Cancel"), FormCancel_Current, FALSE, 0, NULL);
	FormLoadControls(&rotatePG);
	rotateDialogCallBack = func;
	wShow(rotateW);
}

static void StartIndexDialog(void * funcVP)
{
	indexDialogCallBack_t func = funcVP;
	if (indexW == NULL)
		indexW = FormCreateDialog(&indexPG, MakeWindowTitle(_("Select Index")),
		                          _("Ok"), IndexEnterOk,
		                          _("Cancel"), FormCancel_Current, FALSE, 0, NULL);
	FormLoadControls(&indexPG);
	indexDialogCallBack = func;
	trackIndex[0] = '\0';
	wShow(indexW);
}

static void StartMoveDialog(void * funcVP)
{
	moveDialogCallBack_t func = funcVP;
	if (moveW == NULL)
		moveW = FormCreateDialog(&movePG, MakeWindowTitle(_("Move")),
		                         _("Ok"), MoveEnterOk,
		                         _("Cancel"), FormCancel_Current,
		                         FALSE, 0, NULL);

	FormLoadControls(&movePG);
	moveDialogCallBack = func;
	wShow(moveW);
}

static void MoveEnterOk(const void * unused)
{
	FormFetchData(&movePG);
	if ( moveValue.x != 0.0 ||
	     moveValue.y != 0.0 ) {
		moveDialogCallBack(&moveValue);
	}
	wHide(moveW);
}

static void IndexEnterOk(const void * unused)
{
	FormFetchData(&indexPG);
	indexDialogCallBack(trackIndex);
	wHide(indexW);
}

static void RotateEnterOk(const void * unused)
{
	FormFetchData(&rotatePG);
	if ( rotateValue != 0.0 ) {
		rotateDialogCallBack(I2VP(rotateValue * 1000));
	}
	wHide(rotateW);
}


EXPORT void AddMoveMenu(wMenu_p m, moveDialogCallBack_t func)
{
	wMenuPushCreate(m, "", _("Enter Move ..."), 0,
	                StartMoveDialog, func);
}

EXPORT void AddIndexMenu(wMenu_p m, indexDialogCallBack_t func)
{
	wMenuPushCreate(m, "cmdSelectIndex", _("Select Track Index ..."), 0,
	                StartIndexDialog, func);
}

//All values multiplied by 100 to support decimal points from PD_FLOAT
EXPORT void AddRotateMenu(wMenu_p m, rotateDialogCallBack_t func)
{
	wMenuPushCreate(m, "", _("180 "), 0, func, I2VP(180000));
	wMenuPushCreate(m, "", _("90  CW"), 0, func, I2VP(90000));
	wMenuPushCreate(m, "", _("45  CW"), 0, func, I2VP(45000));
	wMenuPushCreate(m, "", _("30  CW"), 0, func, I2VP(30000));
	wMenuPushCreate(m, "", _("15  CW"), 0, func, I2VP(15000));
	wMenuPushCreate(m, "", _("15  CCW"), 0, func, I2VP(360000 - 15000));
	wMenuPushCreate(m, "", _("30  CCW"), 0, func, I2VP(360000 - 30000));
	wMenuPushCreate(m, "", _("45  CCW"), 0, func, I2VP(360000 - 45000));
	wMenuPushCreate(m, "", _("90  CCW"), 0, func, I2VP(360000 - 90000));
	wMenuPushCreate(m, "", _("Enter Angle ..."), 0,
	                StartRotateDialog, func);
}

/*****************************************************************************
 *
 * MISC HELPERS
 *
 */



static void ChkLoad(void * unused)
{
	Confirm(_("Load"), DoLoad);
}

static void ChkExamples( void * unused )
{
	Confirm(_("examples"), DoExamples);
}

static void ChkRevert(void * unused)
{
	if (changed) {
		int rc;
		rc = wNoticeWithIcon(NT_WARNING,
		                     _("Do you want to return to the last saved state?\n\n"
		                       "Revert will cause all changes done since last save to be lost."),
		                     _("_Revert"), _("_Cancel"));
		if (rc) {
			/* load the file */
			char *filename = GetLayoutFullPath();
			LoadTracks(1, &filename, I2VP(1));   //Keep background
		}
	}
}

static char * fileListPathName;
static void AfterFileList(void)
{
	DoFileList(0, NULL, fileListPathName);
}

static void ChkFileList(int index, const char * label, void * data)
{
	fileListPathName = (char*) data;
	Confirm(_("Load"), AfterFileList);
}

/*
 * File > Recent files is greyed out while its list is empty (Development
 * Issues #79). Call it after adding to fileList_ml.
 */
EXPORT void RecentFilesMenuUpdate(void)
{
	wMenuMenuEnable(recentFilesM, wMenuListGetCount(fileList_ml) > 0);
}


static void DoCommandBIndirect(void * cmdInxP)
{
	wIndex_t cmdInx;
	cmdInx = *(wIndex_t*) cmdInxP;
	DoCommandB(I2VP(cmdInx));
}

void ToggleSetInMenuToolbar(wControl_p menuItem, wControl_p toolbarButton,
                            wBool_t newState)
{
	wMenuToggleSet(menuItem, newState);

	if (toolbarButton) {
		wButtonSetBusy(toolbarButton, newState);
	}
}

/**
 * Set magnets state
 */
EXPORT int MagneticSnap(int state)
{
	int oldState = magneticSnap;
	magneticSnap = state;
	wPrefSetInteger("misc", "magnets", magneticSnap);

	ToggleSetInMenuToolbar(magnetsMI, magnetsB, magneticSnap);

	return oldState;
}

/**
 * Toggle magnets on/off. Additional flag to avoid recursive calls while
 * UI elements in toolbar and menu are sync'ed
 */
static void MagneticSnapToggle(void * unused)
{
	MagneticSnap(!magneticSnap);
	// static int inTransition = FALSE;
	// if (!inTransition) {
	// 	inTransition = TRUE;
	// 	MagneticSnap(!magneticSnap);
	// 	inTransition = FALSE;
	// }
}


EXPORT void SelectFont(void * unused)
{
	wSelectFont(_("XTrackCAD Font"));
}

#define MAX_STICKY_GROUPS 32

EXPORT long stickySet = 0;
static wControl_p stickyW;
static const char * stickyLabels[MAX_STICKY_GROUPS + 1];
// Stable per-group persistence key (a command's or button group's helpKey),
// parallel to stickyLabels. Indexed by stickyIndex, which is only a stable
// identifier within one run -- the bit position it maps to can shift across
// builds whenever a command's IC_STICKY flag changes (see SF #591 / commit
// 6080), so the ini file is keyed by this string, never by stickyIndex.
static const char * stickyKeys[MAX_STICKY_GROUPS + 1];

// Sticky button tracking
static int stickyCnt = 0;

static paramData_t stickyPLs[] = { {
		PD_TOGGLE, &stickySet, "set", PDO_NOPSHUPD|PDO_NOPREF,
		stickyLabels, "", 0
	}
};
static paramGroup_t stickyPG = { "sticky", PGO_RECORD, stickyPLs,COUNT( stickyPLs )};

static void StickyOk(const void * unused)
{
	long changes = GetChanges( &stickyPG );

	// stickyPLs' "set" field is PDO_NOPREF, so the generic dialog Ok
	// handler never persists stickySet as a raw bitmask (its bit meaning
	// isn't stable across builds). Persist per-key instead.
	for (int i = 0; i < stickyCnt; i++) {
		if (stickyKeys[i]) {
			wPrefSetInteger("sticky", stickyKeys[i], (stickySet >> i) & 1L);
		}
	}
	wPrefFlush(NULL);

	wHide(stickyW);
	DoChangeNotification(changes);
}


static void StickyChange( long changes )
{
}

EXPORT void DoSticky(void * unused)
{
	if (!stickyW) {
		FormRegister(&stickyPG);

		stickyW = FormCreateDialog(&stickyPG, MakeWindowTitle(_("Sticky Commands")),
		                           _("Ok"), StickyOk,
		                           _("Cancel"), FormCancel_Restore,
		                           TRUE, F_RESIZE, NULL);
	}
	FormLoadControls(&stickyPG);
	wShow(stickyW);
}

/*****************************************************************************
 *
 * DEBUG DIALOG
 *
 */

static wControl_p debugW;

static int debugCnt = 0;
static paramIntegerRange_t r0_100 = { 0, 100, 80 };
static void DebugOk(const void * unused);
static paramData_t debugPLs[30];
static paramData_t p0[] = {
	{ PD_BUTTON, TestMallocs, "test", PDO_DLGHORZ, NULL, N_("Test Mallocs") }
};

#define MAX_ACTIVE_LOGS	30
static long debug_values[MAX_ACTIVE_LOGS];
static int debug_index[MAX_ACTIVE_LOGS];

static paramGroup_t debugPG = { "debug", 0, debugPLs, 0 };

static void DebugOk(const void * unused)
{
	for (int i = 0; i<debugCnt; i++) {
		logTable(debug_index[i]).level = debug_values[i];
	}
	wHide(debugW);
}

static void CreateDebugW(void)
{
	debugPG.paramCnt = debugCnt+1;
	FormRegister(&debugPG);
	debugW = FormCreateDialog(&debugPG, MakeWindowTitle(_("Debug")),
	                          _("Ok"),DebugOk,
	                          _("Cancel"), FormCancel_Current, FALSE, 0, NULL);
	wHide(debugW);
}

static void InitDebug(const char * label, long * valueP)
{
	CHECK( debugCnt+1 < COUNT( debugPLs ) );
	memset(&debugPLs[debugCnt+1], 0, sizeof debugPLs[debugCnt]);
	debugPLs[debugCnt+1].type = PD_LONG;
	debugPLs[debugCnt+1].valueP = valueP;
	debugPLs[debugCnt+1].nameStr = CAST_AWAY_CONST label;
	debugPLs[debugCnt+1].winData = &r0_100;
	debugPLs[debugCnt+1].winLabel = label;
	debugCnt++;
}

static void DebugInit(void * unused)
{

	if (!debugW) {
		debugPLs[0] = p0[0];
		BOOL_T default_line = FALSE;
		debugCnt = 0;    //Reset to start building the dynamic dialog over again
		int i = 0;
		for ( int inx=0; inx<logTable_da.cnt && inx < MAX_ACTIVE_LOGS; inx++ ) {
			if (logTable(inx).name[0] ) {
				debug_values[i] = logTable(inx).level;
				debug_index[i] = inx;
				InitDebug(logTable(inx).name,&debug_values[i]);
				i++;
			} else {
				if (!default_line) {
					debug_values[i] = logTable(inx).level;
					debug_index[i] = inx;
					InitDebug("Default Trace",&debug_values[i]);
					i++;
					default_line = TRUE;
				}
			}
		}

		//FormCreateControls( &debugPG, NULL );
		CreateDebugW();
	}
	FormLoadControls( &debugPG );
	wShow(debugW);
}


/*****************************************************************************
 *
 * ENABLE MENUS
 *
 */

EXPORT void EnableMenus( void )
{
	int inx;
	BOOL_T enable;
	for (inx = 0; inx < menuPG.paramCnt; inx++) {
		if (menuPG.paramPtr[inx].control == NULL) {
			continue;
		}
		enable = !(((menuPG.paramPtr[inx].option & IC_SELECTED)
		            && selectedTrackCount <= 0)
		           || ((programMode == MODE_TRAIN
		                && (menuPG.paramPtr[inx].option & (IC_MODETRAIN_TOO | IC_MODETRAIN_ONLY))
		                == 0)
		               || (programMode != MODE_TRAIN
		                   && (menuPG.paramPtr[inx].option & IC_MODETRAIN_ONLY) != 0)));
		wMenuPushEnable(menuPG.paramPtr[inx].control, enable);
	}
}
/*****************************************************************************
 *
 * RECENT MESSAGES LIST
 *
 */

static wControl_p messageList_ml;
#define MESSAGE_LIST_EMPTY			N_("No Messages")

EXPORT void MessageListAppend(
        const char * cp1,
        const char * msgSrc )
{
	static wBool_t messageListIsEmpty = TRUE;
	// a message shown before the menus are made, e.g. a missing icon file
	// (Development Issues #95), has no Messages menu to go into yet
	if ( messageList_ml == NULL ) {
		return;
	}
	if ( messageListIsEmpty ) {
		wMenuListDelete(messageList_ml, _(MESSAGE_LIST_EMPTY));
		messageListIsEmpty = FALSE;
	}
	wMenuListAdd(messageList_ml, 0, cp1, _(msgSrc));
}


static void ShowMessageHelp(int index, const char * label, void * data)
{
	char msgKey[STR_SIZE];
	const char *cp, *msgSrc;
	msgSrc = (char*) data;
	if (!msgSrc) {
		return;
	}
	cp = strchr(msgSrc, '\t');
	if (cp == NULL) {
		snprintf(msgKey, STR_SIZE, _("No help for %s"), msgSrc);
		wNoticeWithIcon( NT_INFORMATION, msgKey, _("Ok"), NULL);
		return;
	}
	memcpy(msgKey, msgSrc, cp - msgSrc);
	msgKey[cp - msgSrc] = 0;
	wHelp(msgKey);
}

/*****************************************************************************
 *
 * Balloon Help
 *
 */

// defined in ${BUILDIR}/app/bin/bllnhlp.c
extern wTooltip_t tooltipTexts[];

#ifdef DEBUG
#define CHECK_BALLOONHELP
/*#define CHECK_UNUSED_BALLOONHELP*/
#endif
#ifdef CHECK_UNUSED_BALLOONHELP
static void ShowUnusedBalloonHelp(void);
#endif


#ifdef CHECK_UNUSED_BALLOONHELP
int * balloonHelpCnts;
#endif

EXPORT const char * GetBalloonHelpStr(const char * helpKey)
{
	wTooltip_t * bh;
#ifdef CHECK_UNUSED_BALLOONHELP
	if ( balloonHelpCnts == NULL ) {
		for ( bh=tooltipTexts; bh->name; bh++ );
		balloonHelpCnts = (int*)malloc( (sizeof *(int*)0) * (bh-tooltipTexts) );
		memset( balloonHelpCnts, 0, (sizeof *(int*)0) * (bh-tooltipTexts) );
	}
#endif
	for (bh = tooltipTexts; bh->name; bh++) {
		if (strcmp(bh->name, helpKey) == 0) {
#ifdef CHECK_UNUSED_BALLOONHELP
			balloonHelpCnts[(bh-tooltipTexts)]++;
#endif
			return _(bh->value);
		}
	}
#ifdef CHECK_BALLOONHELP
	fprintf( stderr, _("No balloon help for %s\n"), helpKey );
#endif
	return _("No Help");
}

#ifdef CHECK_UNUSED_BALLOONHELP
static void ShowUnusedBalloonHelp( void )
{
	int cnt;
	for ( cnt=0; tooltipTexts[cnt].name; cnt++ )
		if ( balloonHelpCnts[cnt] == 0 ) {
			fprintf( stderr, "unused BH %s\n", tooltipTexts[cnt].name );
		}
}
#endif

/*****************************************************************************
 *
 * CREATE MENUS
 *
 */

wControl_p AddToolbarButton(const char* helpStr, wIcon_p icon, long options,
                            wButtonCallBack_p action, void* context)
{
	wControl_p bb;

	if (context == NULL) {
		for (wIndex_t inx = 0; inx < menuPG.paramCnt; inx++) {
			if (action != DoCommandB && menuPG.paramPtr[inx].valueP == I2VP(action)) {
				// button is used to trigger a menu entry
				context = &menuPG.paramPtr[inx];
				action = FormMenuPush;
				menuPG.paramPtr[inx].context = I2VP(buttonCnt);
				menuPG.paramPtr[inx].option |= IC_PLAYBACK_PUSH;
				break;
			}
		}
	}
	long opt = 0L;
	if (options & IC_ABUT) {
		opt = BO_ABUT;
	}

	HandleCmdGroupChange(cmdGroup);

	if (options & IC_TOGGLE) {
		LOG( log_menu, 2, ( "Toggle toolbar button: %s\n", helpStr ) );
		bb = wToggleCreateForToolbar(mainW, 0, 0, helpStr, icon,
		                             opt | BO_ICON, 0, action, context);
	} else if (options & IC_STICKY) {
		LOG( log_menu, 2, ( "Sticky toolbar button: %s\n", helpStr ) );
		bb = wStickyCreateForToolbar(mainW, 0, 0, helpStr, icon,
		                             opt | BO_ICON, 0, action, context);
	} else {
		LOG( log_menu, 2, ( "Normal toolbar button: %s\n", helpStr ) );
		bb = wButtonCreateForToolbar(mainW, 0, 0, helpStr, icon,
		                             opt | BO_ICON, 0, action, context);
	}

	ToolbarControlAdd(bb, options, cmdGroup);

	return bb;
}

/*****************************************************************************
 *
 * CONSTANTS AND ENUMS
 *
 */



// Maximum number of sticky button groups
#ifndef MAX_STICKY_GROUPS
#define MAX_STICKY_GROUPS 32
#endif

/*****************************************************************************
 *
 * STATIC VARIABLES
 *
 */

// Button group state - managed by ButtonGroupBegin/End
static const char *buttonGroupMenuTitle = NULL;
static const char *buttonGroupHelpKey = NULL;
static const char *buttonGroupStickyLabel = NULL;

// Static menu state for button groups
static wMenu_p commandsSubmenu = NULL;
static wMenu_p popup1Submenu = NULL;
static wMenu_p popup2Submenu = NULL;

// Track previous cmdGroup to detect changes
static int prevCmdGroup = -1;
static wControl_p currentSplitButton = NULL;  // Track active split button

/*****************************************************************************
 *
 * HELPER FUNCTIONS
 *
 */

/**
 * Get the appropriate popup menus based on option flags.
 *
 * \param options Option flags (IC_POPUP2, IC_POPUP3, etc.)
 * \param p1m OUT First popup menu
 * \param p2m OUT Second popup menu
 */
static void GetPopupMenus(long options, wMenu_p *p1m, wMenu_p *p2m)
{
	if (!p1m || !p2m) {
		return;
	}

	if (options & IC_POPUP2) {
		*p1m = popup1aM;
		*p2m = popup2aM;
	} else if (options & IC_POPUP3) {
		*p1m = popup1mM;
		*p2m = popup2mM;
	} else {
		*p1m = popup1M;
		*p2m = popup2M;
	}
}

/**
 * Create submenus for a button group.
 *
 * \param menu Main menu to add submenu to
 * \param options Option flags
 * \return TRUE on success, FALSE on failure
 */
static wBool_t CreateButtonGroupSubmenus(wMenu_p menu, long options)
{
	if (!menu || !buttonGroupMenuTitle) {
		return FALSE;
	}

	// Create main commands submenu
	commandsSubmenu = wMenuMenuCreate(menu, "", buttonGroupMenuTitle);
	if (!commandsSubmenu) {
		fprintf(stderr, "ERROR: Failed to create commands submenu\n");
		return FALSE;
	}

	// Determine which popup menus to use
	wMenu_p popup1Parent, popup2Parent;

	if (options & IC_POPUP2) {
		popup1Parent = popup1aM;
		popup2Parent = popup2aM;
	} else if (options & IC_POPUP3) {
		popup1Parent = popup1mM;
		popup2Parent = popup2mM;
	} else {
		popup1Parent = popup1M;
		popup2Parent = popup2M;
	}

	// Create popup submenus
	popup1Submenu = wMenuMenuCreate(popup1Parent, "", buttonGroupMenuTitle);
	popup2Submenu = wMenuMenuCreate(popup2Parent, "", buttonGroupMenuTitle);

	if (!popup1Submenu || !popup2Submenu) {
		fprintf(stderr, "ERROR: Failed to create popup submenus\n");
		return FALSE;
	}

	return TRUE;
}

/**
 * Setup sticky button behavior and update sticky labels.
 *
 * \param options Option flags
 * \param newButtonGroup TRUE if this is a new button group
 * \param nameStr Button name
 * \param helpKey Stable help key for this button (never NULL, see
 *        AddMenuButton); used as the persistence key when this call
 *        allocates a new sticky group, in place of buttonGroupHelpKey
 * \param stickyIndexOut OUT Index of sticky group (if created)
 * \return Sticky mask for this button, or 0 if not sticky
 */
static long SetupStickyBehavior(long options, wBool_t newButtonGroup,
                                const char *nameStr, const char *helpKey,
                                int *stickyIndexOut)
{
	// Not a sticky button
	if (!(options & IC_STICKY)) {
		return 0;
	}

	int stickyIndex;
	wBool_t allocating = (buttonGroupPopupM == NULL || newButtonGroup);

	// Check if we need to start a new sticky group
	if (allocating) {
		// Validate we haven't exceeded maximum groups
		if (stickyCnt >= MAX_STICKY_GROUPS) {
			fprintf(stderr, "ERROR: Exceeded maximum sticky groups (%d)\n",
			        MAX_STICKY_GROUPS);
			return 0;
		}

		// Allocate new sticky group
		stickyIndex = stickyCnt;
		stickyCnt++;
	} else {
		// Use existing sticky group
		stickyIndex = stickyCnt - 1;
	}

	// Set the label for this sticky group
	// Use group label if in a button group, otherwise use button name
	if (buttonGroupPopupM != NULL && buttonGroupStickyLabel != NULL) {
		stickyLabels[stickyIndex] = buttonGroupStickyLabel;
	} else if (nameStr) {
		stickyLabels[stickyIndex] = nameStr;
	} else {
		stickyLabels[stickyIndex] = "Unknown";
	}

	// Calculate sticky mask
	long stickyMask = 1L << stickyIndex;

	if (allocating) {
		// Persist/restore by stable key, not by stickyIndex: the bit
		// position a command gets here can shift across builds whenever
		// any earlier-registered command's IC_STICKY flag is added or
		// removed (this has happened, see SF #591 / commit 6080), which
		// would otherwise silently misapply a stale saved bitmask to the
		// wrong commands -- including ones that opted out via
		// IC_INITNOTSTICKY.
		const char *key = (buttonGroupPopupM != NULL && buttonGroupHelpKey != NULL)
		                  ? buttonGroupHelpKey : helpKey;
		stickyKeys[stickyIndex] = key;

		long onOff = (options & IC_INITNOTSTICKY) == 0;
		if (key) {
			wPrefGetInteger("sticky", key, &onOff, onOff);
		}
		if (onOff) {
			stickySet |= stickyMask;
		} else {
			stickySet &= ~stickyMask;
		}
	}

	if (stickyIndexOut) {
		*stickyIndexOut = stickyIndex;
	}

	return stickyMask;
}


/**
 * Check if a dropdown menu will be needed for this button.
 * This is used to determine if a split button should be created.
 *
 * \return TRUE if this button will trigger creation of a dropdown menu
 */

static wBool_t WillNeedDropdown(void)
{
	// Dropdown is needed if we're about to start a new button group
	return (buttonGroupMenuTitle != NULL && buttonGroupPopupM == NULL);
}

/**
 * Add a gap after the previous command group using a separator.
 * The gap size depends on whether BG_BIGGAP was set in the previous cmdGroup.
 *
 * \param prevGroup Previous command group flags
 */
static void AddGapAfterGroup(int prevGroup)
{
	if (prevGroup < 0) {
		return;  // No previous group
	}

	// Determine gap width based on previous group's flags
	int width = (prevGroup & BG_BIGGAP) ? 16 : 8;

	// Create invisible separator
	wControl_p separator = wSeparatorCreateForToolbar(mainW, width);

	if (separator) {
		long option = (prevGroup & BG_BIGGAP) ? BO_BIGGAP : BO_GAP;
		ToolbarGapAdd(separator, option, prevGroup);
	}
}

/**
 * Check if cmdGroup has changed and add gap if needed.
 * Should be called at the start of AddMenuButton.
 *
 * \param currentGroup Current cmdGroup value
 */
static void HandleCmdGroupChange(int currentGroup)
{
	// Check if this is a new command group
	if (prevCmdGroup >= 0 && prevCmdGroup != currentGroup) {
		// cmdGroup changed - add gap after previous group
		AddGapAfterGroup(prevCmdGroup);
	}

	// Update tracked cmdGroup
	prevCmdGroup = currentGroup;
}
/*****************************************************************************
 *
 * MAIN FUNCTION
 *
 */

/**
 * Add a menu button with toolbar button and menu entries.
 */
EXPORT wIndex_t AddMenuButton(wMenu_p menu, procCommand_t command,
                              const char *helpKey, const char *nameStr,
                              wIcon_p icon, int reqLevel, long options,
                              long acclKey, void *context)
{
	if (!menu || !helpKey || !nameStr) {
		return -1;
	}

	// Handle command group changes
	HandleCmdGroupChange(cmdGroup);

	wIndex_t buttInx = -1;
	wBool_t newButtonGroup = FALSE;
	long stickyMask = 0;
	wControl_p cmdMenus[NUM_CMDMENUS] = {NULL, NULL, NULL, NULL};

	// ========================================================================
	// Toolbar Button Creation
	// ========================================================================

	if (icon != NULL) {
		if (buttonGroupPopupM != NULL) {
			// Already in button group
			if (currentSplitButton != NULL) {
				// Split button already exists - keep its current icon (the first one)
				// Don't update icon or context during group building
				buttInx = buttonCnt - 1;
			} else {
				// Regular button group
				if (buttonCnt < 2) {
					return -1;
				}
				buttInx = buttonCnt - 2;
			}
		} else {
			// Not in button group yet
			wBool_t useSplitButton = WillNeedDropdown();

			if (useSplitButton) {
				// Create popup menu first
				buttonGroupPopupM = wMenuPopupCreate(mainW, buttonGroupMenuTitle);
				if (!buttonGroupPopupM) {
					return -1;
				}

				// Create button using existing function
				buttInx = buttonCnt;
				wControl_p button = AddToolbarButton(helpKey, icon, options,
				                                     DoCommandB, I2VP(commandCnt));

				if (button) {
					// Wrap it as a split button (modifies button in place)
					wButtonMakeSplit(button, buttonGroupPopupM);
					currentSplitButton = button;
				}

				newButtonGroup = TRUE;
				CreateButtonGroupSubmenus(menu, options);
			} else {
				// Create regular button
				buttInx = buttonCnt;
				AddToolbarButton(helpKey, icon, options, DoCommandB, I2VP(commandCnt));
			}
		}
	}

	// ========================================================================
	// Sticky Button Setup
	// ========================================================================

	if (nameStr[0] != '\0') {
		int stickyIndex;
		stickyMask = SetupStickyBehavior(options, newButtonGroup, nameStr,
		                                 helpKey, &stickyIndex);
	}

	// ========================================================================
	// Menu Entry Creation
	// ========================================================================

	// nameStr is unchanged since the Sticky Button Setup check above; kept
	// as a separate guard to preserve the phase-by-phase structure of this
	// function rather than merging two logically distinct sections.
	// cppcheck-suppress duplicateCondition
	if (nameStr[0] != '\0') {
		wMenu_p targetMenu = (buttonGroupPopupM && commandsSubmenu) ?
		                     commandsSubmenu : menu;

		cmdMenus[MENU_MAIN] = wMenuPushCreate(targetMenu, helpKey, nameStr,
		                                      acclKey, DoCommandB, I2VP(commandCnt));

		if (buttonGroupPopupM) {
			cmdMenus[MENU_BUTTONGROUP] = wMenuPushCreate(
			                                     buttonGroupPopupM, helpKey, GetBalloonHelpStr(helpKey),
			                                     0, DoCommandB, I2VP(commandCnt));
		}

		if (options & (IC_POPUP | IC_POPUP2 | IC_POPUP3)) {
			wMenu_p popup1Menu, popup2Menu;

			if (buttonGroupPopupM) {
				popup1Menu = popup1Submenu;
				popup2Menu = popup2Submenu;
			} else {
				GetPopupMenus(options, &popup1Menu, &popup2Menu);
			}

			if (!(options & IC_SELECTED) && popup1Menu) {
				cmdMenus[MENU_POPUP1] = wMenuPushCreate(popup1Menu, helpKey,
				                                        nameStr, 0, DoCommandB,
				                                        I2VP(commandCnt));
			}

			if (popup2Menu) {
				cmdMenus[MENU_POPUP2] = wMenuPushCreate(popup2Menu, helpKey,
				                                        nameStr, 0, DoCommandB,
				                                        I2VP(commandCnt));
			}
		}
	}

	// ========================================================================
	// Command Registration
	// ========================================================================

	wIndex_t cmdInx = AddCommand(command, helpKey, nameStr, icon, reqLevel,
	                             options, acclKey, buttInx, stickyMask,
	                             cmdMenus, context);

	return cmdInx;
}

/*****************************************************************************
 *
 * BUTTON GROUP MANAGEMENT
 *
 */

/**
 * Begin a new button group.
 * Subsequent AddMenuButton calls will be grouped under a dropdown menu.
 *
 * @param menuTitle Title for the button group menu
 * @param helpKey Help key for the group
 * @param stickyLabel Label for sticky button behavior
 */
EXPORT void ButtonGroupBegin(const char *menuTitle, const char *helpKey,
                             const char *stickyLabel)
{
	buttonGroupMenuTitle = menuTitle;
	buttonGroupHelpKey = helpKey;
	buttonGroupStickyLabel = stickyLabel;
	buttonGroupPopupM = NULL;
	currentSplitButton = NULL;

	// Reset submenu pointers for new group
	commandsSubmenu = NULL;
	popup1Submenu = NULL;
	popup2Submenu = NULL;
}

/**
 * End the current button group.
 * Subsequent AddMenuButton calls will create standalone buttons.
 */
EXPORT void ButtonGroupEnd(void)
{
	buttonGroupMenuTitle = NULL;
	buttonGroupHelpKey = NULL;
	buttonGroupStickyLabel = NULL;
	buttonGroupPopupM = NULL;
}

/**  these seem to be menu entries that will be  used by demo playback */

static void MiscMenuItemCreate(wMenu_p m1, wMenu_p m2, const char * name,
                               const char * label, long acclKey, void * func, long option, void * context)
{
	wControl_p mp;
	mp = wMenuPushCreate(m1, name, label, acclKey, FormMenuPush,
	                     &menuPLs[menuPG.paramCnt]);
	if (m2)
		wMenuPushCreate(m2, name, label, acclKey, FormMenuPush,
		                &menuPLs[menuPG.paramCnt]);
	menuPLs[menuPG.paramCnt].control = (wControl_p) mp;
	menuPLs[menuPG.paramCnt].type = PD_MENUITEM;
	menuPLs[menuPG.paramCnt].valueP = func;
	menuPLs[menuPG.paramCnt].nameStr = CAST_AWAY_CONST name;
	menuPLs[menuPG.paramCnt].option = option;
	menuPLs[menuPG.paramCnt].context = context;
	/* FormRegister() sets the group only of the items made before it is
	 * called; without one, an item is recorded as "menu", which playback
	 * doesn't know */
	menuPLs[menuPG.paramCnt].group = &menuPG;

	menuPG.paramCnt++;
	CHECK( menuPG.paramCnt < COUNT(menuPLs) );
}

//static wMenu_p toolbarM;
static addButtonCallBack_t paramFilesCallback;

// wPrintSetup() takes a wPrintSetupCallBack_p, but its callback parameter is
// never used (see app/wlib/gtk3lib/print.c) -- this wrapper lets it be used
// as a menu/toolbar callback without casting through a mismatched signature.
static void PrintSetupMenuCB(void *context)
{
	wPrintSetup(NULL);
}

// wMenuPopupShow() takes a wControl_p (an ordinary object pointer,
// representation-identical to void*); this wrapper matches
// wButtonCallBack_p's real signature instead of casting through a mismatch.
static void ZoomChooserButtonCB(void *context)
{
	wMenuPopupShow((wControl_p)context);
}

EXPORT void CreateMenus(void)
{
	log_menu =  LogFindIndex( "menu" );
	wMenu_p fileM, editM, viewM, optionM, macroM, helpM,
	        manageM, addM, changeM, drawM, reportsM;
	wMenu_p zoomM, zoomSubM;

	wControl_p zoomInM, zoomOutM, zoomExtentsM;
	InitToolbar();

	wInitTooltip( tooltipTexts, TooltipsGetCount() );
	// -d missinghints=1 lists the menu items and buttons without a hint
	// (RegressionHints.main).
	int log_missinghints = LogFindIndex( "missinghints" );
	if ( log_missinghints > 0 && logTable( log_missinghints ).level > 0 ) {
		wTooltipListMissing( TRUE );
	}
	fileM = wMenuBarAdd(mainW, "menuFile", _("_File"));
	editM = wMenuBarAdd(mainW, "menuEdit", _("_Edit"));
	viewM = wMenuBarAdd(mainW, "menuView", _("_View"));
	addM = wMenuBarAdd(mainW, "menuAdd", _("_Add"));
	changeM = wMenuBarAdd(mainW, "menuChange", _("_Change"));
	drawM = wMenuBarAdd(mainW, "menuDraw", _("_Draw"));
	manageM = wMenuBarAdd(mainW, "menuManage", _("_Manage"));
	reportsM = wMenuBarAdd(mainW, "menuReports", _("_Reports"));
	optionM = wMenuBarAdd(mainW, "menuOption", _("_Options"));
	macroM = wMenuBarAdd(mainW, "menuMacro", _("Mac_ro"));
	helpM = wMenuBarAdd(mainW, "menuHelp", _("_Help"));

	/*
	 * POPUP MENUS
	 */
	/* Select Commands */
	/* Select All */
	/* Select All Current */

	/* Common View Commands Menu */
	/* Zoom In/Out */
	/* Snap Grid Menu */
	/* Show/Hide Map */
	/* Show/Hide Background */

	/* Selected Commands */
	/*--------------*/
	/* DeSelect All */
	/* Select All */
	/* Select All Current */
	/*--------------*/
	/* Quick Move */
	/* Quick Rotate */
	/* Quick Align */
	/*--------------*/
	/* Move To Current Layer */
	/* Move/Rotate Cmds */
	/* Cut/Paste/Delete */
	/* Group/Un-group Selected */
	/*----------*/
	/* Thick/Thin */
	/* Bridge/Roadbed/Tunnel */
	/* Ties/NoTies */
	/*-----------*/
	/* More Commands */

	popup1M = wMenuPopupCreate(mainW, _("Context Commands"));
	popup2M = wMenuPopupCreate(mainW, _("Shift Context Commands"));
	MiscMenuItemCreate(popup1M, popup2M, "cmdUndo", _("Undo"), 0,
	                   UndoUndo, 0, NULL);
	MiscMenuItemCreate(popup1M, popup2M, "cmdRedo", _("Redo"), 0,
	                   UndoRedo, 0, NULL);
	/* Zoom */
	wMenuPushCreate(popup1M, "cmdZoomIn", _("Zoom In"), 0,
	                DoZoomUp, I2VP(1));
	wMenuPushCreate(popup2M, "cmdZoomIn", _("Zoom In"), 0,
	                DoZoomUp, I2VP(1));
	wMenuPushCreate(popup1M, "cmdZoomOut", _("Zoom Out"), 0,
	                DoZoomDown, I2VP(1));
	wMenuPushCreate(popup2M, "cmdZoomOut", _("Zoom Out"), 0,
	                DoZoomDown, I2VP(1));
	wMenuPushCreate(popup1M, "cmdZoomExtents", _("Zoom Extents"), 0,
	                DoZoomExtents, I2VP(1));
	wMenuPushCreate(popup2M, "cmdZoomExtents", _("Zoom Extents"), 0,
	                DoZoomExtents, I2VP(1));
	/* Display toggles — created here to preserve menu order, registered in
	 * their ToggleGroups later once the view-menu masters are established. */
	wMenuToggle_p p1GridEnable = wMenuToggleCreate(popup1M, "cmdGridEnable",
	                             _("Enable SnapGrid"), 0, FALSE, SnapGridEnable, NULL);
	wMenuToggle_p p2GridEnable = wMenuToggleCreate(popup2M, "cmdGridEnable",
	                             _("Enable SnapGrid"), 0, FALSE, SnapGridEnable, NULL);
	wMenuToggle_p p1GridShow = wMenuToggleCreate(popup1M, "cmdGridShow",
	                           _("Show SnapGrid"), 0, FALSE, SnapGridShow, NULL);
	wMenuToggle_p p2GridShow = wMenuToggleCreate(popup2M, "cmdGridShow",
	                           _("Show SnapGrid"), 0, FALSE, SnapGridShow, NULL);
	wMenuToggle_p p1MagSnap = wMenuToggleCreate(popup1M, "cmdMagneticSnap",
	                          _("Enable Magnetic Snap"), 0, FALSE, MagneticSnapToggle, NULL);
	wMenuToggle_p p2MagSnap = wMenuToggleCreate(popup2M, "cmdMagneticSnap",
	                          _("Enable Magnetic Snap"), 0, FALSE, MagneticSnapToggle, NULL);
	wMenuToggle_p p1MapShow = wMenuToggleCreate(popup1M, "cmdMapShow",
	                          _("Show/Hide Map"), 0, FALSE, MapWindowToggleShow, NULL);
	wMenuToggle_p p2MapShow = wMenuToggleCreate(popup2M, "cmdMapShow",
	                          _("Show/Hide Map"), 0, FALSE, MapWindowToggleShow, NULL);
	wMenuToggle_p p1BgShow = wMenuToggleCreate(popup1M, "cmdBackgroundShow",
	                         _("Show/Hide Background"), 0, FALSE, BackgroundToggleShow, NULL);
	wMenuToggle_p p2BgShow = wMenuToggleCreate(popup2M, "cmdBackgroundShow",
	                         _("Show/Hide Background"), 0, FALSE, BackgroundToggleShow, NULL);
	wMenuSeparatorCreate(popup1M);
	wMenuSeparatorCreate(popup2M);
	/* Copy/Paste */
	MiscMenuItemCreate(popup2M, NULL, "cmdCut", _("Cut"), 0,
	                   EditCut, 0, NULL);
	MiscMenuItemCreate(popup2M, NULL, "cmdCopy", _("Copy"), 0,
	                   EditCopy, 0, NULL);
	MiscMenuItemCreate(popup1M, popup2M, "cmdPaste", _("Paste"), 0,
	                   EditPaste, 0, NULL);
	MiscMenuItemCreate(popup2M, NULL, "cmdClone", _("Clone"), 0,
	                   EditClone, 0, NULL);
	/*Select*/
	MiscMenuItemCreate(popup1M, popup2M, "cmdSelectAll", _("Select All"), 0,
	                   SetAllTrackSelectCB, 0, I2VP(1));
	MiscMenuItemCreate(popup1M, popup2M, "cmdSelectCurrentLayer",
	                   _("Select Current Layer"), 0,
	                   SelectCurrentLayer, 0, NULL);
	MiscMenuItemCreate(popup2M, NULL, "cmdDeselectAll", _("Deselect All"), 0,
	                   SetAllTrackSelectCB, 0, I2VP(FALSE));
	wMenuPushCreate(popup1M, "cmdSelectIndex", _("Select Track Index..."), 0,
	                StartIndexDialog, &SelectByIndex);
	wMenuPushCreate(popup2M, "cmdSelectIndex", _("Select Track Index..."), 0,
	                StartIndexDialog, &SelectByIndex);
	/* Modify */
	wMenuPushCreate(popup2M, "cmdMove", _("Move"), 0,
	                DoCommandBIndirect, &moveCmdInx);
	wMenuPushCreate(popup2M, "cmdRotate", _("Rotate"), 0,
	                DoCommandBIndirect, &rotateCmdInx);
	wMenuSeparatorCreate(popup1M);
	wMenuSeparatorCreate(popup2M);
	MiscMenuItemCreate(popup2M, NULL, "cmdDelete", _("Delete"), 0,
	                   SelectDeleteCB, 0, NULL);
	wMenuSeparatorCreate(popup2M);
	popup1aM = wMenuMenuCreate(popup1M, "", _("Add..."));
	popup2aM = wMenuMenuCreate(popup2M, "", _("Add..."));
	wMenuSeparatorCreate(popup2M);
	wMenuSeparatorCreate(popup1M);
	popup1mM = wMenuMenuCreate(popup1M, "", _("More..."));
	popup2mM = wMenuMenuCreate(popup2M, "", _("More..."));

	/*
	 * FILE MENU
	 */
	MiscMenuItemCreate(fileM, NULL, "clear", _("_New ..."), ACCL_NEW,
	                   DoClear, 0, NULL);
	wMenuPushCreate(fileM, "load", _("_Open ..."), ACCL_OPEN,
	                ChkLoad, NULL);

	recentFilesM = wMenuMenuCreate(fileM, "menuRecentlyUsedFiles",
	                               _("Recent files"));
	fileList_ml = wMenuListCreate(recentFilesM, "fileListMenu", NEWEST_TOP,
	                              NUM_FILELIST,
	                              ChkFileList);
	// Each entry's context is a MyStrdup() copy of its path, freed when the
	// entry leaves the list (Development Issues #112)
	wMenuListSetFreeProc(fileList_ml, MyFree);
	RecentFilesMenuUpdate();

	wMenuSeparatorCreate(fileM);

	wMenuPushCreate(fileM, "save", _("_Save"), ACCL_SAVE,
	                DoSave, NULL);
	wMenuPushCreate(fileM, "saveAs", _("Save _As ..."), ACCL_SAVEAS,
	                DoSaveAs, NULL);
	wMenuPushCreate(fileM, "revert", _("Revert"), ACCL_REVERT,
	                ChkRevert, NULL);

	cmdGroup = BG_FILE | BG_BIGGAP;
	AddToolbarButton("clear", CreateToolbarIconFromResource("doc-new.png"),
	                 IC_MODETRAIN_TOO, DoClear, NULL);
	AddToolbarButton("load", CreateToolbarIconFromResource("doc-open.png"),
	                 IC_MODETRAIN_TOO, ChkLoad, NULL);
	AddToolbarButton("save", CreateToolbarIconFromResource("doc-save.png"),
	                 IC_MODETRAIN_TOO, DoSave, NULL);
	wMenuSeparatorCreate(fileM);

	cmdGroup = BG_PRINT;
	MiscMenuItemCreate(fileM, NULL, "printSetup", _("P_rint Setup ..."),
	                   ACCL_PRINTSETUP, PrintSetupMenuCB, 0,
	                   I2VP(0));
	InitCmdPrint(fileM);
	AddToolbarButton("menuFile-setup",
	                 CreateToolbarIconFromResource("doc-setup.png"),
	                 IC_MODETRAIN_TOO, PrintSetupMenuCB, I2VP(0));

	wMenuSeparatorCreate(fileM);

	wMenu_p importM = wMenuMenuCreate(fileM, "menuImport", _("_Import"));
	MiscMenuItemCreate(importM, NULL, "cmdImport", _("_XTrackCAD Import (xti) ..."),
	                   ACCL_IMPORT,
	                   DoImportObjects, 0, I2VP(0));
	MiscMenuItemCreate(importM, NULL, "cmdImportModule",
	                   _("XTrackCAD _Module (xti) ..."),
	                   ACCL_IMPORT_MOD,
	                   DoImportModule, 0, I2VP(1));
	MiscMenuItemCreate(importM, NULL, "cmdImportDxf",
	                   _("_Drawing Interchange Format (dxf) ..."),
	                   ACCL_IMPORT_DXF,
	                   DoImportDxf, 0, I2VP(1));

	wMenu_p exportM = wMenuMenuCreate(fileM, "menuExport", _("E_xport"));
	MiscMenuItemCreate(exportM, NULL, "cmdExport", _("_XTrackCAD Export (xti)..."),
	                   ACCL_EXPORT,
	                   DoExport, IC_SELECTED, NULL);
	MiscMenuItemCreate(exportM, NULL, "cmdOutputbitmap", _("_Bitmap (jpg, png)..."),
	                   ACCL_PRINTBM, OutputBitMapInit(), 0,
	                   NULL);
	MiscMenuItemCreate(exportM, NULL, "cmdExportDXF",
	                   _("_Drawing Interchange Format (dxf)..."),
	                   ACCL_EXPORTDXF, DoExportDxf, 0,
	                   NULL);
#if XTRKCAD_CREATE_SVG
	MiscMenuItemCreate( exportM, NULL, "cmdExportSVG",
	                    _("_Scalable Vector Graphics (svg)..."),
	                    ACCL_EXPORTSVG, DoExportSVG, 0, NULL);
#endif

	/* SF #789: no IC_SELECTED above -- the shared Print/Export filter
	 * (dprintexportfilter.h) is an alternative scope to canvas selection,
	 * not an addition to it, so these must stay enabled with nothing
	 * selected; DoExportDxf/DoExportSVG check for that case themselves. */
	MiscMenuItemCreate(fileM, NULL, "cmdPrintExportFilter",
	                   _("Filter Layers/Groups for Print/Export..."),
	                   ACCL_PRINTEXPORTFILTER, DoPrintExportFilter, 0, NULL);
	wMenuSeparatorCreate(fileM);

	paramFilesCallback = ParamFilesInit();
	MiscMenuItemCreate(fileM, NULL, "cmdPrmfile", _("Parameter _Files ..."),
	                   ACCL_PARAMFILES, paramFilesCallback, 0, NULL);
	MiscMenuItemCreate(fileM, NULL, "cmdFileNote", _("No_tes ..."), ACCL_NOTES,
	                   DoNote, 0, NULL);


	//fileList_ml = wMenuListCreate(fileM, "menuFileList", NEWEST_TOP, NUM_FILELIST,
	//                              ChkFileList);
	wMenuSeparatorCreate(fileM);
	wMenuPushCreate(fileM, "quit", _("E_xit"), 0,
	                DoQuit, NULL);

	InitCmdExport();

	AddToolbarButton("menuFile-parameter",
	                 CreateToolbarIconFromResource("parameter.png"),
	                 IC_MODETRAIN_TOO, paramFilesCallback, NULL);

	cmdGroup = BG_ZOOM;
	zoomUpB = AddToolbarButton("cmdZoomIn",
	                           CreateToolbarIconFromResource("zoom-in.png"),
	                           IC_MODETRAIN_TOO, DoZoomUp, NULL);
	zoomM = wMenuPopupCreate(mainW, "");
	AddToolbarButton("cmdZoom", CreateToolbarIconFromResource("zoom-choose.png"),
	                 IC_MODETRAIN_TOO,
	                 ZoomChooserButtonCB, zoomM);
	zoomDownB = AddToolbarButton("cmdZoomOut",
	                             CreateToolbarIconFromResource("zoom-out.png"),
	                             IC_MODETRAIN_TOO, DoZoomDown, NULL);
	zoomExtentsB = AddToolbarButton("cmdZoomExtent",
	                                CreateToolbarIconFromResource("zoom-extent.png"),
	                                IC_MODETRAIN_TOO, DoZoomExtents, NULL);

	cmdGroup = BG_UNDO;
	undoB = AddToolbarButton("cmdUndo", CreateToolbarIconFromResource("undo.png"),
	                         0,
	                         UndoUndo, NULL);
	redoB = AddToolbarButton("cmdRedo", CreateToolbarIconFromResource("redo.png"),
	                         0,
	                         UndoRedo, NULL);

	wControlActive((wControl_p) undoB, FALSE);
	wControlActive((wControl_p) redoB, FALSE);
	InitCmdUndo();

	/*
	 * EDIT MENU
	 */
	MiscMenuItemCreate(editM, NULL, "cmdUndo", _("_Undo"), ACCL_UNDO,
	                   UndoUndo, 0, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdRedo", _("R_edo"), ACCL_REDO,
	                   UndoRedo, 0, NULL);
	wMenuSeparatorCreate(editM);
	MiscMenuItemCreate(editM, NULL, "cmdCut", _("Cu_t"), ACCL_CUT,
	                   EditCut, IC_SELECTED, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdCopy", _("_Copy"), ACCL_COPY,
	                   EditCopy, IC_SELECTED, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdPaste", _("_Paste"), ACCL_PASTE,
	                   EditPaste, 0, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdClone", _("C_lone"), ACCL_CLONE,
	                   EditClone, 0, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdDelete", _("De_lete"), ACCL_DELETE,
	                   SelectDeleteCB, IC_SELECTED, NULL);
	MiscMenuItemCreate(editM, NULL, "cmdMoveToCurrentLayer",
	                   _("Move To Current Layer"), ACCL_MOVCURLAYER,
	                   MoveSelectedTracksToCurrentLayer,
	                   IC_SELECTED, NULL);
	wMenuSeparatorCreate( editM );
	menuPLs[menuPG.paramCnt].context = I2VP(1);
	MiscMenuItemCreate( editM, NULL, "cmdSelectAll", _("Select _All"),
	                    ACCL_SELECTALL, SetAllTrackSelectCB, 0, I2VP(TRUE) );
	MiscMenuItemCreate( editM, NULL, "cmdSelectCurrentLayer",
	                    _("Select Current Layer"), ACCL_SETCURLAYER, SelectCurrentLayer, 0, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdSelectLayersGroups",
	                    _("Select Layers/Groups ..."), 0L, InitSelectLayersDialog(), 0, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdSelectByIndex", _("Select By Index"), 0L,
	                    StartIndexDialog, 0, &SelectByIndex );
	MiscMenuItemCreate( editM, NULL, "cmdDeselectAll", _("_Deselect All"),
	                    ACCL_DESELECTALL, SetAllTrackSelectCB, 0, I2VP(FALSE) );
	MiscMenuItemCreate( editM, NULL,  "cmdSelectInvert", _("_Invert Selection"), 0L,
	                    InvertTrackSelect, 0, NULL);
	MiscMenuItemCreate( editM, NULL,  "cmdSelectOrphaned",
	                    _("Select Stranded Track"), 0L, OrphanedTrackSelect, 0, NULL);
	wMenuSeparatorCreate( editM );
	MiscMenuItemCreate( editM, NULL, "cmdTunnel", _("Tu_nnel"), ACCL_TUNNEL,
	                    SelectTunnel, IC_SELECTED, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdBridge", _("B_ridge"), ACCL_BRIDGE,
	                    SelectBridge, IC_SELECTED, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdRoadbed", _("_Roadbed"), ACCL_ROADBED,
	                    SelectRoadbed, IC_SELECTED, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdTies", _("Ties/NoTies"), ACCL_TIES,
	                    SelectTies, IC_SELECTED, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdAbove", _("Move to _Front"), ACCL_ABOVE,
	                    SelectAbove, IC_SELECTED, NULL);
	MiscMenuItemCreate( editM, NULL, "cmdBelow", _("Move to _Back"), ACCL_BELOW,
	                    SelectBelow, IC_SELECTED, NULL);

	wMenuSeparatorCreate( editM );
	MiscMenuItemCreate( editM, NULL, "cmdWidth0", _("Thin Tracks"), ACCL_THIN,
	                    SelectTrackWidth, IC_SELECTED, I2VP(0) );
	MiscMenuItemCreate( editM, NULL, "cmdWidth2", _("Medium Tracks"), ACCL_MEDIUM,
	                    SelectTrackWidth, IC_SELECTED, I2VP(2) );
	MiscMenuItemCreate( editM, NULL, "cmdWidth3", _("Thick Tracks"), ACCL_THICK,
	                    SelectTrackWidth, IC_SELECTED, I2VP(3) );

	/*
	 * VIEW MENU
	 */

	zoomInM = wMenuPushCreate(viewM, "menuEdit-zoomIn", _("Zoom _In"),
	                          ACCL_ZOOMIN, DoZoomUp, I2VP(1));
	zoomSubM = wMenuMenuCreate(viewM, "menuEdit-zoomTo", _("_Zoom"));
	zoomOutM = wMenuPushCreate(viewM, "menuEdit-zoomOut", _("Zoom _Out"),
	                           ACCL_ZOOMOUT, DoZoomDown, I2VP(1));
	zoomExtentsM = wMenuPushCreate(viewM, "menuEdit-zoomExtents",
	                               _("Zoom _Extents"),
	                               0, DoZoomExtents, I2VP(0));
	wMenuSeparatorCreate(viewM);

	InitCmdZoom(zoomM, zoomSubM, NULL, NULL);

	/* these menu choices and toolbar buttons are synonymous and should be treated as such */
	wControlLinkedSet((wControl_p) zoomInM, (wControl_p) zoomUpB);
	wControlLinkedSet((wControl_p) zoomOutM, (wControl_p) zoomDownB);
	wControlLinkedSet((wControl_p) zoomExtentsM, (wControl_p) zoomExtentsB);

	wMenuPushCreate(viewM, "menuEdit-redraw", _("_Redraw"), ACCL_REDRAW,
	                (wMenuCallBack_p) MainRedraw, NULL);
	wMenuPushCreate(viewM, "menuEdit-redraw", _("Redraw All"), ACCL_REDRAWALL,
	                (wMenuCallBack_p) DoRedraw, NULL);
	wMenuSeparatorCreate(viewM);

	/* Read grid prefs before creating the toggles so that the ToggleGroup
	 * masters start in the correct state.  If we used hardcoded FALSE here,
	 * wToggleGroupSetActive() in InitSnapGridButtons() would change the master
	 * from FALSE to the pref value, firing notify_active → SnapGridEnable /
	 * SnapGridShow, which would immediately invert the state. */
	long gridHorzEnable, gridVertEnable, gridShow;
	wPrefGetInteger("grid", "horzenable", &gridHorzEnable, 1);
	wPrefGetInteger("grid", "vertenable", &gridVertEnable, 1);
	wPrefGetInteger("grid", "show",       &gridShow,       0);

	snapGridEnableMI = wMenuToggleCreate(viewM, "cmdGridEnable",
	                                     _("Enable SnapGrid"), ACCL_SNAPENABLE,
	                                     (wBool_t)(gridHorzEnable || gridVertEnable),
	                                     SnapGridEnable, NULL);
	wToggleGroupRegister(snapGridEnableMI, TOGGLEGRP_GRID_ENABLE);

	snapGridShowMI = wMenuToggleCreate(viewM, "cmdGridShow", _("Show SnapGrid"),
	                                   ACCL_SNAPSHOW,
	                                   (wBool_t)gridShow, SnapGridShow, NULL);
	wToggleGroupRegister(snapGridShowMI, TOGGLEGRP_GRID_SHOW);
	InitGrid(viewM);

	// visibility toggle for anchors
	// get the start value
	long anchors_long;
	wPrefGetInteger("misc", "anchors", &anchors_long, 1);
	magneticSnap = anchors_long ? TRUE : FALSE;
	magnetsMI = wMenuToggleCreate(viewM, "cmdMagneticSnap",
	                              _("Enable Magnetic Snap"),
	                              0, magneticSnap,
	                              MagneticSnapToggle, NULL);
	wToggleGroupRegister(magnetsMI, TOGGLEGRP_MAGNETS);

	mapShowMI = wMenuToggleCreate(viewM, "cmdMapShow", _("Show/Hide Map"),
	                              ACCL_MAPSHOW, MapGetVisiblePref(),
	                              MapWindowToggleShow, NULL);
	wToggleGroupRegister(mapShowMI, TOGGLEGRP_MAP_VISIBLE);

	wMenuSeparatorCreate(viewM);

	MiscMenuItemCreate(viewM, NULL, "cmdToolbarOpt", _("_Toolbar Options..."),
	                   0L, DoToolbar, IC_MODETRAIN_TOO, NULL);

	cmdGroup = BG_EASE;
	InitCmdEasement();

	cmdGroup = BG_SNAP;
	InitSnapGridButtons();
	magnetsB = AddToolbarButton("cmdMagneticSnap",
	                            CreateToolbarIconFromResource("magnet.png"),
	                            IC_MODETRAIN_TOO | IC_TOGGLE, MagneticSnapToggle, NULL);
	wToggleGroupRegister(magnetsB, TOGGLEGRP_MAGNETS);
	wToggleGroupSetActive(TOGGLEGRP_MAGNETS, magneticSnap);

	// wControlLinkedSet(magnetsMI,  magnetsB);
	// wButtonSetBusy(magnetsB, (wBool_t) magneticSnap);

	mapShowB = AddToolbarButton("cmdMapShow",
	                            CreateToolbarIconFromResource("map.png"),
	                            IC_MODETRAIN_TOO | IC_TOGGLE, MapWindowToggleShow, NULL);
	wToggleGroupRegister(mapShowB, TOGGLEGRP_MAP_VISIBLE);
	wToggleGroupSetActive(TOGGLEGRP_MAP_VISIBLE, mapVisible);

	/* Register popup toggles as ToggleGroup members now that all masters
	 * exist.  G_BINDING_SYNC_CREATE immediately syncs each item to the
	 * master state, so the FALSE passed at creation time is irrelevant. */
	wToggleGroupRegister(p1GridEnable, TOGGLEGRP_GRID_ENABLE);
	wToggleGroupRegister(p2GridEnable, TOGGLEGRP_GRID_ENABLE);
	wToggleGroupRegister(p1GridShow,   TOGGLEGRP_GRID_SHOW);
	wToggleGroupRegister(p2GridShow,   TOGGLEGRP_GRID_SHOW);
	wToggleGroupRegister(p1MagSnap,    TOGGLEGRP_MAGNETS);
	wToggleGroupRegister(p2MagSnap,    TOGGLEGRP_MAGNETS);
	wToggleGroupRegister(p1MapShow,    TOGGLEGRP_MAP_VISIBLE);
	wToggleGroupRegister(p2MapShow,    TOGGLEGRP_MAP_VISIBLE);
	wToggleGroupRegister(p1BgShow,     TOGGLEGRP_BG_VISIBLE);
	wToggleGroupRegister(p2BgShow,     TOGGLEGRP_BG_VISIBLE);

	/*
	 * ADD MENU
	 */

	cmdGroup = BG_TRKCRT;
	InitCmdStraight(addM);
	InitCmdCurve(addM);
	InitCmdParallel(addM);
	InitCmdTurnout(addM);
	InitCmdHandLaidTurnout(addM);
	InitCmdStruct(addM);
	InitCmdHelix(addM);
	InitCmdTurntable(addM);

	cmdGroup = BG_CONTROL;
	ButtonGroupBegin( _("Control Element"), "cmdControlElements",
	                  _("Control Element") );
	InitCmdBlock(addM);
	InitCmdSwitchMotor(addM);
	InitCmdSignal(addM);
	InitCmdControl(addM);
	InitCmdSensor(addM);
	ButtonGroupEnd();

	/*
	 * CHANGE MENU
	 */
	cmdGroup = BG_SELECT;
	InitCmdDescribe(changeM);
	InitCmdSelect(changeM);
	InitCmdPan(viewM);

	wMenuSeparatorCreate(changeM);

	cmdGroup = BG_TRKGRP;
	InitCmdMove(changeM);
	InitCmdMoveDescription(changeM);
	InitCmdDelete();
	InitCmdTunnel();
	InitCmdTies();
	InitCmdBridge();
	InitCmdRoadbed();
	InitCmdAboveBelow();

	cmdGroup = BG_TRKMOD;
	InitCmdModify(changeM);
	InitCmdCornu(changeM);

	MiscMenuItemCreate(changeM, NULL, "cmdRescale", _("Change Scale"), 0,
	                   DoRescale, IC_SELECTED, NULL);


	wMenuSeparatorCreate(changeM);

	InitCmdJoin(changeM);
	InitCmdSplit(changeM);

	wMenuSeparatorCreate(changeM);

	InitCmdPull(changeM);

	wMenuSeparatorCreate(changeM);

	MiscMenuItemCreate(changeM, NULL, "cmdAddElevations",
	                   _("Raise/Lower Elevations"), ACCL_CHGELEV,
	                   ShowAddElevations, IC_SELECTED,
	                   NULL);
	InitCmdElevation(changeM);
	InitCmdProfile(changeM);

	MiscMenuItemCreate(changeM, NULL, "cmdClearElevations",
	                   _("Clear Elevations"), ACCL_CLRELEV,
	                   ClearElevations, IC_SELECTED, NULL);
	MiscMenuItemCreate(changeM, NULL, "cmdRecomputeElevations",
	                   _("Recompute Elevations"),
	                   0, RecomputeElevations, 0, NULL);
	FormRegister(&addElevPG);

	/*
	 * DRAW MENU
	 */
	cmdGroup = BG_MISCCRT;
	InitCmdDraw(drawM);
	InitCmdText(drawM);
	InitTrkNote(drawM);

	cmdGroup = BG_RULER;
	InitCmdRuler(drawM);

	/*
	 * OPTION MENU
	 */
	MiscMenuItemCreate(optionM, NULL, "cmdLayout", _("L_ayout..."),
	                   ACCL_LAYOUTW, LayoutInit(), IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "cmdDisplay", _("_Display..."),
	                   ACCL_DISPLAYW, DisplayInit(), IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "cmdCmdopt", _("Co_mmand..."),
	                   ACCL_CMDOPTW, CmdoptInit(), IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "cmdEasement", _("_Easements..."),
	                   ACCL_EASEW, DoEasementRedir,
	                   IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "fontSelW", _("_Fonts..."), ACCL_FONTW,
	                   SelectFont, IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "cmdSticky", _("Stic_ky..."),
	                   ACCL_STICKY, DoSticky, IC_MODETRAIN_TOO,
	                   NULL);
	if (extraButtons) {
		menuPLs[menuPG.paramCnt].context = debugW;
		MiscMenuItemCreate(optionM, NULL, "cmdDebug", _("_Debug..."), 0,
		                   DebugInit, IC_MODETRAIN_TOO, NULL);
	}
	MiscMenuItemCreate(optionM, NULL, "cmdPref", _("_Preferences..."),
	                   ACCL_PREFERENCES, PrefInit(), IC_MODETRAIN_TOO, NULL);
	MiscMenuItemCreate(optionM, NULL, "cmdColor", _("_Colors..."), ACCL_COLORW,
	                   ColorInit(), IC_MODETRAIN_TOO, NULL);

	/*
	 * MACRO MENU
	 */
	wMenuPushCreate(macroM, "cmdRecord", _("_Record ..."), ACCL_RECORD,
	                DoRecord, NULL);
	wMenuPushCreate(macroM, "cmdDemo", _("_Play Back ..."), ACCL_PLAYBACK,
	                DoPlayBack, NULL);

	/*
	 * HELP MENU
	 */

	/* main help window */
	wMenuAddHelp(helpM);

	/* help on recent messages */
	wMenuSeparatorCreate(helpM);
	wMenu_p messageListM = wMenuMenuCreate(helpM, "menuHelpRecentMessages",
	                                       _("Recent Messages"));
	messageList_ml = wMenuListCreate(messageListM, "messageListM", NEWEST_TOP, 10,
	                                 ShowMessageHelp);
	wMenuListAdd(messageList_ml, 0, _(MESSAGE_LIST_EMPTY), NULL);
	wMenuPushCreate(helpM, "menuHelpProblemrep", _("Collect Problem Info..."), 0,
	                DoProblemCollect, NULL);

	/* tip of the day */
	wMenuSeparatorCreate( helpM );
	wMenuPushCreate( helpM, "cmdTip", _("Tip of the Day..."), 0, ShowTip,
	                 I2VP(SHOWTIP_FORCESHOW | SHOWTIP_NEXTTIP));
	demoM = wMenuMenuCreate( helpM, "cmdDemo", _("_Demos") );
	wMenuPushCreate( helpM, "cmdExamples", _("Examples..."), 0, ChkExamples, NULL);

	/* about window */
	wMenuSeparatorCreate(helpM);
	wMenuPushCreate(helpM, "about", _("About"), 0,
	                CreateAboutW, NULL);

	/*
	 * MANAGE MENU
	 */

	cmdGroup = BG_TRAIN;
	InitCmdTrain(manageM);
	wMenuSeparatorCreate(manageM);

	InitNewTurn(
	        wMenuMenuCreate(manageM, "cmdTurnoutNew",
	                        _("Tur_nout Designer...")));

	MiscMenuItemCreate(manageM, NULL, "cmdContmgm",
	                   _("Layout _Control Elements..."), ACCL_CONTMGM,
	                   ControlMgrInit(), 0, NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdGroup", _("_Group..."), ACCL_GROUP,
	                   DoGroup, IC_SELECTED, NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdUngroup", _("_Ungroup"), ACCL_UNGROUP,
	                   DoUngroup, IC_SELECTED, NULL);

	MiscMenuItemCreate(manageM, NULL, "cmdCustmgm",
	                   _("Custom defined parts..."), ACCL_CUSTMGM, CustomMgrInit(),
	                   0, NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdRefreshCompound",
	                   _("Update Turnouts and Structures"), 0,
	                   DoRefreshCompound, 0, NULL);

	MiscMenuItemCreate(manageM, NULL, "cmdCarInventory", _("Car Inventory..."),
	                   ACCL_CARINV, DoCarDlg, IC_MODETRAIN_TOO,
	                   NULL);

	wMenuSeparatorCreate(manageM);

	MiscMenuItemCreate(manageM, NULL, "cmdLayer", _("Layers..."), ACCL_LAYERS,
	                   InitLayersDialog(), 0, NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdLayerGroups", _("Layer Groups..."),
	                   ACCL_LAYERGROUPS, InitLayerGroupsDialog(), 0, NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdManagenotes", _("Notes..."),
	                   ACCL_MANAGENOTES, InitManageNotesDialog(), 0, NULL);
	wMenuSeparatorCreate(manageM);

	MiscMenuItemCreate(manageM, NULL, "cmdEnumerate", _("Parts _List..."),
	                   ACCL_PARTSLIST, EnumerateTracks, 0,
	                   NULL);
	MiscMenuItemCreate(manageM, NULL, "cmdPricelist", _("Price List..."),
	                   ACCL_PRICELIST, PriceListInit(), 0, NULL);

	MiscMenuItemCreate(reportsM, NULL, "cmdReportsUnconnected",
	                   _("_Unconnected Endpoints ..."), ACCL_REPORTSUNCONN,
	                   ReportsUnconnectedEndpoints, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsTurnout",
	                   _("_Turnout Density ..."), ACCL_REPORTSTURNOUT,
	                   ReportsTurnoutDensity, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsTrackLen",
	                   _("Track _Lengths ..."), ACCL_REPORTSTRACKLEN,
	                   ReportsTrackLengths, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsCurveStats",
	                   _("_Curve Stats ..."), ACCL_REPORTSCURVESTATS,
	                   ReportsCurveStats, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsEquipment",
	                   _("_Equipment Suitability ..."), ACCL_REPORTSEQUIPMENT,
	                   ReportsEquipmentSuitability, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsGaps",
	                   _("_Gaps ..."), ACCL_REPORTSGAPS,
	                   ReportsGaps, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsKinked",
	                   _("_Kinked Joints ..."), ACCL_REPORTSKINKED,
	                   ReportsKinkedJoints, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsShort",
	                   _("_Short Tracks ..."), ACCL_REPORTSSHORT,
	                   ReportsShortTracks, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsClearance",
	                   _("Track Cle_arance ..."), ACCL_REPORTSCLEARANCE,
	                   ReportsTrackClearance, 0, NULL);
	MiscMenuItemCreate(reportsM, NULL, "cmdReportsNotes",
	                   _("_Notes ..."), ACCL_REPORTSNOTES,
	                   ReportsNotes, 0, NULL);

	cmdGroup = BG_LAYER;

	InitCmdSelect2(changeM);
	InitCmdDescribe2(changeM);
	InitCmdPan2(changeM);

	InitLayers(BG_LAYER);

	cmdGroup = BG_HOTBAR;
	InitHotBar();

	InitBenchDialog();

	ToolbarLayout(NULL);

	// stickySet is already correctly populated per-key by each
	// SetupStickyBehavior() call above; stickyPLs' "set" field is
	// PDO_NOPREF so FormRegister won't reload/clobber it from the legacy
	// raw-bitmask "sticky"/"set" ini key.
	FormRegister(&stickyPG);
	RegisterChangeNotification( StickyChange );
}


static void InitCmdExport(void)
{
	ButtonGroupBegin( _("Import/Export"), "cmdExportImportSetCmd",
	                  _("Import/Export") );
	cmdGroup = BG_EXPORTIMPORT;
	AddToolbarButton("cmdExport", CreateToolbarIconFromResource("doc-export.png"),
	                 IC_SELECTED | IC_ACCLKEY, DoExport, NULL);
	AddToolbarButton("cmdExportDXF",
	                 CreateToolbarIconFromResource("doc-export-dxf.png"),
	                 IC_ACCLKEY, DoExportDxf,
	                 I2VP(1)); // SF #789: no IC_SELECTED, see menu.c's file-menu registration
	AddToolbarButton("cmdExportBmap",
	                 CreateToolbarIconFromResource("doc-export-bmap.png"), IC_ACCLKEY,
	                 OutputBitMapInit(), NULL);
#if XTRKCAD_CREATE_SVG
	AddToolbarButton("cmdExportSVG",
	                 CreateToolbarIconFromResource("doc-export-svg.png"),
	                 IC_ACCLKEY, DoExportSVG, NULL); // IC_SELECTED |
#endif
	AddToolbarButton("cmdImport", CreateToolbarIconFromResource("doc-import.png"),
	                 IC_ACCLKEY,
	                 DoImportObjects, I2VP(0));
	AddToolbarButton("cmdImportModule",
	                 CreateToolbarIconFromResource("doc-import-mod.png"), IC_ACCLKEY,
	                 DoImportModule, I2VP(1));
	AddToolbarButton("cmdImportDxf",
	                 CreateToolbarIconFromResource("doc-import-dxf.png"), IC_ACCLKEY,
	                 DoImportDxf, I2VP(1));
	ButtonGroupEnd();

	FormRegister( &menuPG );
	AddPlaybackProc( "MENU", MenuPlayback, NULL );

	ButtonGroupEnd();

}
