/** \file listrowtexttest.c
 * Unit tests for wListGetRowText(): the text of a list row as
 * wListFindValue() finds it again. A recording writes it, so that playback
 * finds the row. Recording used to write only the row's first column, so a
 * row picked in a list with more columns (Reports) never played back.
 *
 * The lists are stand-ins: a control with a list store made by
 * wlibNewListStore(), as wListCreate() makes it. No widget is made, so the
 * test needs no display.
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

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>

#include <cmocka.h>

#include <string.h>

#include "wlib.h"
#include "../gtkint.h"

long dontHideCursor;

/* From wlib's main.c, which isn't linked: it has a main() of its own */
GtkApplication *wlibGetApp(void)
{
	return NULL;
}

char *wlibGetAppName(void)
{
	return "listrowtexttest";
}

static wControl_p
NewList(wType_e type, int columns)
{
	wControl_p b = g_malloc0(sizeof *b);

	b->type = type;
	b->attributes.list.listStore = wlibNewListStore(columns);
	return b;
}

/* A row as wListAddValue() adds it: its label is the first column */
static void
AddRow(wControl_p b, const char *row)
{
	GtkTreeIter iter;
	gchar **columns = g_strsplit(row, "\t", -1);

	wlibListStoreAppendRow(b->attributes.list.listStore, &iter,
	                       wlibAllocateListItem(b, columns[0], NULL));
	for (int i = 0; columns[i]; i++) {
		wlibListStoreSetData(b->attributes.list.listStore, &iter, i,
		                     columns[i]);
	}
	g_strfreev(columns);
}

static void
FreeList(wControl_p b)
{
	wlibListStoreClear(b->attributes.list.listStore);
	g_object_unref(b->attributes.list.listStore);
	g_free(b);
}

/* All columns, as wListFindValue() compares them */
static void
AllColumns(void **state)
{
	char text[80];
	wControl_p list = NewList(B_LIST, 3);

	(void)state;
	AddRow(list, "1\tMain\t12.500");
	AddRow(list, "7\tYard\t3.250");

	assert_true(wListGetRowText(list, 1, text, sizeof text));
	assert_string_equal(text, "7\tYard\t3.250");
	assert_int_equal(wListFindValue(list, text), 1);

	assert_true(wListGetRowText(list, 0, text, sizeof text));
	assert_int_equal(wListFindValue(list, text), 0);
	FreeList(list);
}

/* A row with empty columns keeps their tabs */
static void
EmptyColumns(void **state)
{
	char text[80];
	wControl_p list = NewList(B_LIST, 3);

	(void)state;
	AddRow(list, "Peco");
	assert_true(wListGetRowText(list, 0, text, sizeof text));
	assert_string_equal(text, "Peco\t\t");
	assert_int_equal(wListFindValue(list, text), 0);
	FreeList(list);
}

/* A row that isn't there gives no text */
static void
MissingRow(void **state)
{
	char text[80] = "old";
	wControl_p list = NewList(B_LIST, 2);

	(void)state;
	assert_false(wListGetRowText(list, 0, text, sizeof text));
	assert_string_equal(text, "");
	AddRow(list, "a\tb");
	assert_false(wListGetRowText(list, 1, text, sizeof text));
	assert_false(wListGetRowText(list, -1, text, sizeof text));
	FreeList(list);
}

/* The text is cut to the buffer, and terminated */
static void
ShortBuffer(void **state)
{
	char text[6];
	wControl_p list = NewList(B_LIST, 2);

	(void)state;
	AddRow(list, "Turnout\tleft");
	assert_true(wListGetRowText(list, 0, text, sizeof text));
	assert_string_equal(text, "Turno");
	FreeList(list);
}

/* A combo box gives the label, as before */
static void
ComboBoxLabel(void **state)
{
	char text[80];
	wControl_p combo = NewList(B_COMBOBOX, 1);

	(void)state;
	AddRow(combo, "HO");
	assert_true(wListGetRowText(combo, 0, text, sizeof text));
	assert_string_equal(text, "HO");
	FreeList(combo);
}

/* A list with the application's own store (Price List) gives no text */
static void
OwnStore(void **state)
{
	char text[80] = "old";
	GtkTreeIter iter;
	wControl_p list = g_malloc0(sizeof *list);

	(void)state;
	list->type = B_LIST;
	list->attributes.list.listStore = gtk_list_store_new(6, G_TYPE_STRING,
	                                  G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
	                                  G_TYPE_BOOLEAN, G_TYPE_INT);
	gtk_list_store_append(list->attributes.list.listStore, &iter);
	assert_false(wListGetRowText(list, 0, text, sizeof text));
	assert_string_equal(text, "");
	g_object_unref(list->attributes.list.listStore);
	g_free(list);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(AllColumns),
		cmocka_unit_test(EmptyColumns),
		cmocka_unit_test(MissingRow),
		cmocka_unit_test(ShortBuffer),
		cmocka_unit_test(ComboBoxLabel),
		cmocka_unit_test(OwnStore),
	};

	return cmocka_run_group_tests(tests, NULL, NULL);
}
