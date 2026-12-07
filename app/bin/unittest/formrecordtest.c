/** \file formrecordtest.c
 * Unit tests for recording dialogs (form/macro.c, Development Issues #108):
 * FormGroupRecord() writes a dialog's values as PARAMETER lines, which
 * ParamPlayback() (macro.c) reads back, and FormStartRecord() writes the
 * groups marked PGO_RECORD when a recording starts.
 *
 * RecordVPrintf() (macro.c) is replaced by one that keeps what is written,
 * and DialogGroupIter() by one that walks this file's groups. The list
 * control is a stand-in with three columns: wListGetValues() gives the label
 * of its current row, the first column, and wListGetRowText() the whole row,
 * which is what playback finds.
 */

/*  XTrackCad - Model Railroad CAD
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

#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <setjmp.h>
#include <cmocka.h>

#include "common.h"
#include "form.h"
#include "formprivate.h"
#include "misc.h"

char message[STR_HUGE_SIZE];

/* What has been recorded since the last Reset() */
static char recorded[4096];

void RecordVPrintf(const char *format, va_list args)
{
	size_t len = strlen(recorded);
	vsnprintf(recorded + len, sizeof recorded - len, format, args);
}

void RecordPrintf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	RecordVPrintf(format, args);
	va_end(args);
}

/* The stand-in list control: its current row (-1: text typed into a combo
 * box), that row's label and its whole text */
static char listControl;
#define LIST_CONTROL ((wControl_p)&listControl)
#define LIST_ROW 4
static wIndex_t listCurrent;
static const char *listLabel;

wIndex_t wListGetValues(wControl_p bl, char *labelStr, int labelSize,
                        void **listDataRet, void **itemDataRet)
{
	assert_ptr_equal(bl, LIST_CONTROL);
	snprintf(labelStr, labelSize, "%s", listLabel);
	if (listDataRet) {
		*listDataRet = NULL;
	}
	if (itemDataRet) {
		*itemDataRet = NULL;
	}
	return listCurrent;
}

wBool_t wListGetRowText(wControl_p b, wIndex_t row, char *text, int size)
{
	assert_ptr_equal(b, LIST_CONTROL);
	if (row != LIST_ROW) {
		text[0] = '\0';
		return FALSE;
	}
	snprintf(text, size, "%s", "Peco\tCode 83\tHO");
	return TRUE;
}

/* The dialogs FormStartRecord() walks through */
static paramGroup_cp *dialogs[4];

paramGroup_cp * DialogGroupIter(paramGroup_cp *ppg)
{
	paramGroup_cp **pp = dialogs;
	if (ppg != NULL) {
		while (*pp != ppg) {
			pp++;
		}
		pp++;
	}
	return *pp;
}

/* A dialog with one field of each kind that is recorded */
static long valLong, valRadio, valToggle, valSkipped;
static wIndex_t valList, valDropList, valComboList;
static wDrawColor valColor;
static FLOAT_T valFloat;
static char valString[40];

static paramData_t testPLs[] = {
	{ PD_LONG, &valLong, "count" },
	{ PD_RADIO, &valRadio, "mode" },
	{ PD_TOGGLE, &valToggle, "flags" },
	{ PD_LIST, &valList, "list" },
	{ PD_DROPLIST, &valDropList, "droplist" },
	{ PD_COMBOLIST, &valComboList, "combolist" },
	{ PD_COLORLIST, &valColor, "color" },
	{ PD_FLOAT, &valFloat, "length", PDO_DIM },
	{ PD_STRING, valString, "name", 0, NULL, NULL, 0, NULL, sizeof valString },
	/* Not recorded */
	{ PD_LONG, &valSkipped, "norecord", PDO_NORECORD },
	{ PD_LONG, &valSkipped, "dlgignore", PDO_DLGIGNORE },
	{ PD_LONG, NULL, "novalue" },
	{ PD_LONG, &valSkipped, NULL },
	{ PD_BUTTON, NULL, "button" },
	{ PD_MESSAGE, &valSkipped, "message" },
	{ PD_TEXT, &valSkipped, "text" },
};
static paramGroup_t testPG = { "test", PGO_RECORD, testPLs, COUNT(testPLs) };

static paramData_t otherPLs[] = {
	{ PD_LONG, &valSkipped, "other" },
};
static paramGroup_t otherPG = { "other", 0, otherPLs, COUNT(otherPLs) };

static FILE *recordFile;

static int Setup(void **state)
{
	(void)state;
	recorded[0] = '\0';
	valLong = 42;
	valRadio = 2;
	valToggle = 5;
	valSkipped = 99;
	valList = 3;
	valDropList = 1;
	valComboList = 0;
	valColor = wRGB(255, 128, 0);
	valFloat = 12.5;
	strcpy(valString, "Main yard");
	for (int i = 0; i < COUNT(testPLs); i++) {
		testPLs[i].control = NULL;
	}
	testPLs[3].control = LIST_CONTROL;
	listCurrent = LIST_ROW;
	listLabel = "Peco";
	recordFile = tmpfile();
	assert_non_null(recordFile);
	return 0;
}

static int Teardown(void **state)
{
	(void)state;
	FormStartRecord(NULL);
	fclose(recordFile);
	return 0;
}

/* Recording is off: nothing is written */
static void NotRecording(void **state)
{
	(void)state;
	FormStartRecord(NULL);
	FormGroupRecord(&testPG);
	FormMacroRecord("PARAMETER %s %s\n", "test", "ok");
	assert_string_equal(recorded, "");
}

/* Each kind of field gives one line, then the group's own line */
static void RecordsEachKind(void **state)
{
	(void)state;
	dialogs[0] = NULL;
	FormStartRecord(recordFile);
	FormGroupRecord(&testPG);
	assert_string_equal(recorded,
	                    "PARAMETER test count 42\n"
	                    "PARAMETER test mode 2\n"
	                    "PARAMETER test flags 5\n"
	                    "PARAMETER test list 3 Peco\tCode 83\tHO\n"
	                    "PARAMETER test droplist 1 \n"
	                    "PARAMETER test combolist 0 \n"
	                    "PARAMETER test color 16744448\n"
	                    "PARAMETER test length 12.500000\n"
	                    "PARAMETER test name Main yard\n"
	                    "PARAMETER GROUP test\n");
}

/* Text typed into a combo box, not a row of its list, is written as typed */
static void RecordsTypedText(void **state)
{
	(void)state;
	dialogs[0] = NULL;
	listCurrent = -1;
	listLabel = "Code 100";
	FormStartRecord(recordFile);
	FormGroupRecord(&testPG);
	assert_non_null(strstr(recorded, "PARAMETER test list 3 Code 100\n"));
}

/* An empty string field gives an empty value, which plays back as empty */
static void RecordsEmptyString(void **state)
{
	(void)state;
	dialogs[0] = NULL;
	valString[0] = '\0';
	FormStartRecord(recordFile);
	FormGroupRecord(&testPG);
	assert_non_null(strstr(recorded, "PARAMETER test name \n"));
}

/*
 * A distance is recorded closely enough that playing it back gives the value
 * that was entered. Distances are held in inches, so 9 mm is 0.3543307...;
 * written to 0.001 inch it played back as 8.99 mm.
 */
static void RecordsDistanceExactly(void **state)
{
	(void)state;
	static const FLOAT_T entered[] = {
		9.0 / 25.4,		/* 9 mm */
		1.0 / 64.0,		/* 1/64" */
		1234.5 / 25.4,	/* 1234.5 mm */
		0.0004,
	};
	dialogs[0] = NULL;
	FormStartRecord(recordFile);
	for (int i = 0; i < COUNT(entered); i++) {
		recorded[0] = '\0';
		valFloat = entered[i];
		FormGroupRecord(&testPG);
		const char *line = strstr(recorded, "PARAMETER test length ");
		assert_non_null(line);
		/* As ParamPlayback() reads it */
		FLOAT_T played = atof(line + strlen("PARAMETER test length "));
		if (fabs(played - entered[i]) > 1e-6) {
			fail_msg("%.9f was recorded as %.9f", entered[i], played);
		}
	}
}

/* Starting a recording writes the groups marked PGO_RECORD, and only them */
static void StartRecordWritesRecordGroups(void **state)
{
	(void)state;
	static paramGroup_cp otherCP = &otherPG;
	static paramGroup_cp testCP = &testPG;
	dialogs[0] = &otherCP;
	dialogs[1] = &testCP;
	dialogs[2] = NULL;
	FormStartRecord(recordFile);
	assert_non_null(strstr(recorded, "PARAMETER GROUP test\n"));
	assert_null(strstr(recorded, "other"));
}

/* FormMacroRecord() writes what it is given, as Ok and Cancel do */
static void MacroRecord(void **state)
{
	(void)state;
	dialogs[0] = NULL;
	FormStartRecord(recordFile);
	FormMacroRecord("PARAMETER %s %s\n", "test", "ok");
	assert_string_equal(recorded, "PARAMETER test ok\n");
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test_setup_teardown(NotRecording, Setup, Teardown),
		cmocka_unit_test_setup_teardown(RecordsEachKind, Setup, Teardown),
		cmocka_unit_test_setup_teardown(RecordsTypedText, Setup, Teardown),
		cmocka_unit_test_setup_teardown(RecordsEmptyString, Setup, Teardown),
		cmocka_unit_test_setup_teardown(RecordsDistanceExactly, Setup, Teardown),
		cmocka_unit_test_setup_teardown(StartRecordWritesRecordGroups, Setup, Teardown),
		cmocka_unit_test_setup_teardown(MacroRecord, Setup, Teardown),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
