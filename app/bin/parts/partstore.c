/**
 * \file   partstore.c
 * \brief  Access to list for parts
 *
 * \author Martin Fischer
 */

/*  XTrackCad - Model Railroad CAD
 *  Copyright (C) 2005, 2025 Dave Bullis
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

#include "partsprivate.h"
#include <parts.h>
#include <wlib.h>
#include <datastore.h>
#include <string.h>

DataStore *
PartListStoreNew(void *selectChange, const char *editRenderer,
                 void (*edited)(int row, char *newvalue))
{

	DataStore* store = g_malloc(sizeof(DataStore));
	store->listStore = gtk_list_store_new(NUM_COLUMNS,
	                                      G_TYPE_STRING,
	                                      G_TYPE_STRING,
	                                      G_TYPE_STRING,
	                                      G_TYPE_STRING,
	                                      G_TYPE_BOOLEAN,
	                                      G_TYPE_INT
	                                     );

	store->selectionChanged = selectChange;
	store->editable = editRenderer;
	store->edited = G_CALLBACK(edited);
	return store;
}

void
PartListAddToListbox(wControl_p list, DataStore *store)
{
	wListSetStore(list, store);
}

void
PartListStoreClear(DataStore* store)
{
	gtk_list_store_clear(store->listStore);
}

int
PartListStoreAddPart(DataStore* store, const Part* part)
{
	GtkTreeIter iter;

	gtk_list_store_append(store->listStore, &iter);
	gtk_list_store_set(store->listStore, &iter,
	                   COLUMN_DESCRIPTION, part->description,
	                   COLUMN_MANUFACTURER, part->manufacturer,
	                   COLUMN_PARTNO, part->partno,
	                   COLUMN_PRICE, part->price,
	                   COLUMN_INVALIDPRICE, part->is_invalid,
	                   COLUMN_COUNT, part->count,
	                   -1);

	// get the zero based index of the newly added row
	// GTK_TREE_MODEL() is GTK's own type-check-cast macro (through
	// GTypeInstance*); required, unavoidable GTK idiom.
	// NOLINTNEXTLINE(bugprone-casting-through-void)
	return(gtk_tree_model_iter_n_children(GTK_TREE_MODEL(store->listStore),
	                                      NULL) - 1);
}

/**
 * Number of rows in the list.
 *
 * \param store IN the list
 * \return the number of rows
 */
unsigned
PartListStoreCount(DataStore* store)
{
	// NOLINTNEXTLINE(bugprone-casting-through-void)
	return((unsigned)gtk_tree_model_iter_n_children(
	               GTK_TREE_MODEL(store->listStore), NULL));
}

/**
 * Number of rows whose price is marked invalid.
 *
 * \param store IN the list
 * \return the number of invalid rows
 */
unsigned
PartListStoreCountInvalid(DataStore* store)
{
	GtkTreeIter iter;
	unsigned count = 0;
	// NOLINTNEXTLINE(bugprone-casting-through-void)
	GtkTreeModel *model = GTK_TREE_MODEL(store->listStore);
	gboolean valid = gtk_tree_model_get_iter_first(model, &iter);

	while (valid) {
		gboolean invalid;

		gtk_tree_model_get(model, &iter, COLUMN_INVALIDPRICE, &invalid, -1);
		if (invalid) {
			count++;
		}
		valid = gtk_tree_model_iter_next(model, &iter);
	}
	return(count);
}

/**
 * Get a copy of a row. The strings in \a part are copies: free them with
 * PartListStoreFreePart().
 *
 * \param store IN the list
 * \param index IN zero based row number
 * \param part OUT the row's data, all NULL or 0 if the row doesn't exist
 * \return true if the row exists
 */
bool PartListStoreGetPart(DataStore* store, unsigned index, Part* part)
{
	GtkTreeIter iter;
	gboolean invalid = FALSE;

	memset(part, 0, sizeof(*part));

	// GTK_TREE_MODEL() is GTK's own type-check-cast macro; required,
	// unavoidable GTK idiom.
	// NOLINTNEXTLINE(bugprone-casting-through-void)
	if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(store->listStore),
	                                   &iter, NULL, (gint)index)) {
		return(false);
	}

	// NOLINTNEXTLINE(bugprone-casting-through-void)
	gtk_tree_model_get(GTK_TREE_MODEL(store->listStore), &iter,
	                   COLUMN_DESCRIPTION, &part->description,
	                   COLUMN_MANUFACTURER, &part->manufacturer,
	                   COLUMN_PARTNO, &part->partno,
	                   COLUMN_PRICE, &(part->price),
	                   COLUMN_INVALIDPRICE, &invalid,
	                   COLUMN_COUNT, &(part->count),
	                   -1
	                  );
	part->is_invalid = invalid;

	return(true);
}

/**
 * Free the strings PartListStoreGetPart() copied into \a part.
 *
 * \param part IN OUT the part, its strings are NULL afterwards
 */
void PartListStoreFreePart(Part* part)
{
	g_free(part->description);
	g_free(part->manufacturer);
	g_free(part->partno);
	g_free(part->price);
	part->description = NULL;
	part->manufacturer = NULL;
	part->partno = NULL;
	part->price = NULL;
}

/**
 * Set the price text of a row and mark it valid or invalid.
 *
 * \param store IN the list
 * \param index IN zero based row number
 * \param price IN the price text
 * \param invalid IN true if the price is invalid
 * \return true if the row was marked invalid before
 */
bool PartListUpdatePrice(DataStore* store, unsigned index, char * price,
                         bool invalid)
{
	GtkTreeIter iter;
	gboolean wasInvalid = FALSE;

	// NOLINTNEXTLINE(bugprone-casting-through-void)
	if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(store->listStore),
	                                   &iter, NULL, (gint)index)) {
		return(false);
	}

	// NOLINTNEXTLINE(bugprone-casting-through-void)
	gtk_tree_model_get(GTK_TREE_MODEL(store->listStore), &iter,
	                   COLUMN_INVALIDPRICE, &wasInvalid,
	                   -1);

	gtk_list_store_set(store->listStore, &iter,
	                   COLUMN_PRICE, price,
	                   COLUMN_INVALIDPRICE, invalid,
	                   -1
	                  );

	return(wasInvalid);
}

void PartListRemovePart(DataStore* store, unsigned index)
{

}

