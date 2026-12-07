/** \file partstoretest.c
 * Unit tests for the price list's parts list (parts/partstore.c) and its
 * price checks (parts/partprice.c), SF gtk3issues #111.
 *
 * The list is a plain GtkListStore, so the test needs no display and isn't
 * labelled gtk-display: the sanitizer job checks it for leaks, which covers
 * the strings PartListStoreGetPart() copies.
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
#include <stddef.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include <wlib.h>
#include <datastore.h>
#include <parts.h>

/* What partstore.c calls from wlib */
void wListSetStore(wControl_p list, DataStore *store)
{
}

static void
AddPart(DataStore *store, char *manufacturer, char *description,
        char *partno, char *price)
{
	Part part = { manufacturer, description, partno, false, price, 0 };

	PartListStoreAddPart(store, &part);
}

static DataStore *
NewFilledStore(void)
{
	DataStore *store = PartListStoreNew(NULL, NULL, NULL);

	AddPart(store, "Peco", "Turnout left", "SL-E91", "12.50");
	AddPart(store, "Peco", "Turnout right", "SL-E92", "12.50");
	AddPart(store, "", "Engine shed", "", "0.00");
	return store;
}

static void
FreeStore(DataStore *store)
{
	g_object_unref(store->listStore);
	g_free(store);
}

/* The dialog saved the rows up to the index PartListStoreAddPart()
 * returned, missing the last one. */
static void
CountIncludesLastRow(void **state)
{
	DataStore *store = PartListStoreNew(NULL, NULL, NULL);
	Part part = { "", "Engine shed", "", false, "0.00", 0 };

	assert_int_equal(PartListStoreCount(store), 0);
	assert_int_equal(PartListStoreAddPart(store, &part), 0);
	assert_int_equal(PartListStoreAddPart(store, &part), 1);
	assert_int_equal(PartListStoreCount(store), 2);
	FreeStore(store);
}

static void
GetPartCopiesRow(void **state)
{
	DataStore *store = NewFilledStore();
	Part part;

	assert_true(PartListStoreGetPart(store, 2, &part));
	assert_string_equal(part.manufacturer, "");
	assert_string_equal(part.description, "Engine shed");
	assert_string_equal(part.price, "0.00");
	assert_false(part.is_invalid);
	PartListStoreFreePart(&part);
	assert_null(part.description);
	assert_null(part.price);

	assert_true(PartListStoreGetPart(store, 0, &part));
	assert_string_equal(part.manufacturer, "Peco");
	assert_string_equal(part.partno, "SL-E91");
	PartListStoreFreePart(&part);
	FreeStore(store);
}

/* After the list was rebuilt shorter, the dialog read rows that were gone. */
static void
GetPartMissingRow(void **state)
{
	DataStore *store = NewFilledStore();
	Part part;

	assert_false(PartListStoreGetPart(store, 3, &part));
	assert_null(part.description);
	PartListStoreFreePart(&part);

	PartListStoreClear(store);
	assert_int_equal(PartListStoreCount(store), 0);
	assert_false(PartListStoreGetPart(store, 0, &part));
	PartListStoreFreePart(&part);
	assert_false(PartListUpdatePrice(store, 0, "1.00", true));
	FreeStore(store);
}

/* Done stayed disabled when a bad price was typed twice and fixed once. */
static void
CountInvalidRows(void **state)
{
	DataStore *store = NewFilledStore();
	Part part;

	assert_int_equal(PartListStoreCountInvalid(store), 0);

	assert_false(PartListUpdatePrice(store, 1, "abc", true));
	assert_true(PartListUpdatePrice(store, 1, "xyz", true));
	assert_int_equal(PartListStoreCountInvalid(store), 1);

	assert_true(PartListStoreGetPart(store, 1, &part));
	assert_true(part.is_invalid);
	assert_string_equal(part.price, "xyz");
	PartListStoreFreePart(&part);

	assert_false(PartListUpdatePrice(store, 2, "-", true));
	assert_int_equal(PartListStoreCountInvalid(store), 2);

	assert_true(PartListUpdatePrice(store, 1, "13.00", false));
	assert_int_equal(PartListStoreCountInvalid(store), 1);

	PartListStoreClear(store);
	assert_int_equal(PartListStoreCountInvalid(store), 0);
	FreeStore(store);
}

static void
ParsePrice(void **state)
{
	double price = 99.0;

	assert_true(PartPriceParse("12.5", 0.0, 9999.99, &price));
	assert_true(price == 12.5);
	assert_true(PartPriceParse("0", 0.0, 9999.99, &price));
	assert_true(price == 0.0);
	assert_true(PartPriceParse("9999.99", 0.0, 9999.99, &price));

	/* an invalid price gives 0, never an unset value */
	price = 99.0;
	assert_false(PartPriceParse("", 0.0, 9999.99, &price));
	assert_true(price == 0.0);
	assert_false(PartPriceParse(NULL, 0.0, 9999.99, &price));
	assert_false(PartPriceParse("abc", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("12x", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("12 ", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("-1", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("10000", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("nan", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("inf", 0.0, 9999.99, &price));
	assert_false(PartPriceParse("1e999", 0.0, 9999.99, &price));
	assert_true(price == 0.0);
}

/* A price set back to 0 wasn't saved, so the old price came back. */
static void
SaveZeroPrice(void **state)
{
	assert_true(PartPriceNeedsSave(12.5, false));
	assert_true(PartPriceNeedsSave(12.5, true));
	assert_true(PartPriceNeedsSave(0.0, true));
	assert_false(PartPriceNeedsSave(0.0, false));
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(CountIncludesLastRow),
		cmocka_unit_test(GetPartCopiesRow),
		cmocka_unit_test(GetPartMissingRow),
		cmocka_unit_test(CountInvalidRows),
		cmocka_unit_test(ParsePrice),
		cmocka_unit_test(SaveZeroPrice),
	};

	return cmocka_run_group_tests(tests, NULL, NULL);
}
