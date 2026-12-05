/** \file dpricels.c
 * Price List Dialog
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

#include <stdbool.h>

#include "compound.h"
#include "layout.h"
#include "form.h"
#include <parts.h>
#include <dynstring.h>
#include "paramfile.h"

#define PRICELIST_SECTION "price list"
#define PRICECOLUMN_RENDERER "pricerenderer"
#define FLEXTRACKLENGTH "flex length"
#define FLEXTRACKCOST "flex cost"

static void PriceEdited(int row, char* newvalue);
static void PriceListOk(const void* action);
static void PriceListSave(void);

static wControl_p priceListW;
static DataStore* liststore;

static double priceListFlexLengthV;
static double priceListFlexCostV;

static paramFloatRange_t priceListCostData = { 0.0, 9999.99, 80 };
static paramFloatRange_t priceListFlexData = { 0.0, 999.99, 80 };

static paramData_t priceListPLs[] = {
#define I_PRICELSLIST			(0)
#define priceListSelL			(priceListPLs[I_PRICELSLIST].control)
	{	PD_LIST, NULL, "inx", PDO_NOPREF|PDO_NOPSHUPD, NULL, NULL, BL_NODATASTORE},
#define I_PRICELSFLEXLEN		(1)
	{	PD_FLOAT, &priceListFlexLengthV, "flexlen", PDO_NOPREF/*|PDO_NOPSHUPD*/|PDO_DIM, &priceListFlexData, NULL },
#define I_PRICELSFLEXCOST		(2)
	{	PD_FLOAT, &priceListFlexCostV, "flexcost", PDO_NOPREF/*|PDO_NOPSHUPD*/, &priceListFlexData }
};
static paramGroup_t priceListPG = { "pricelist", PGO_FULLDIALOGFROMBUILDER, priceListPLs, COUNT( priceListPLs ) };


/**
 * Format price to two digits after the decimal separator. The returned string has to be MyFree'd
 * by the caller.
 */
static char* FormatPrice(DynString *out, double price)
{
	DynStringPrintf(out, "%.2f", price);

	return(DynStringToCStr(out));
}

/**
 * Done is active if no price and neither flex track field is invalid.
 *
 * \return true if the dialog's values can be saved
 */
static bool
PriceListIsValid(void)
{
	return(liststore != NULL &&
	       PartListStoreCountInvalid(liststore) == 0 &&
	       !priceListPLs[I_PRICELSFLEXLEN].bInvalid &&
	       !priceListPLs[I_PRICELSFLEXCOST].bInvalid);
}

/**
 * Handler for an edited price: mark the row invalid if the price isn't
 * valid, and enable Done only if no row or field is invalid.
 *
 * \param row IN zero based row number
 * \param newvalue IN the text entered
 */
static void
PriceEdited(int row, char* newvalue)
{
	double price;

	if (PartPriceParse(newvalue, priceListCostData.low,
	                   priceListCostData.high, &price)) {
		DynString format;

		DynStringMalloc(&format, 16);
		PartListUpdatePrice(liststore, row, FormatPrice(&format, price),
		                    false);
		DynStringFree(&format);
	} else {
		PartListUpdatePrice(liststore, row, newvalue, true);
	}

	FormDialogOkActive(&priceListPG, PriceListIsValid());
}

/**
 * Format the key for storing the price in the ini file. manufacturer and part no are optional
 */

static void
FormatKey(DynString* keyPtr, Part* part)
{
	if (part->manufacturer[0]) {

		DynStringPrintf(keyPtr, "%s %s %s",
		                part->manufacturer,
		                part->partno,
		                part->description);
	} else {
		DynStringPrintf(keyPtr, "%s",
		                part->description);
	}
}

/**
 * Save entered price to configuration using part information as key.
 */

static void
SavePrice(Part* this)
{
	double price;
	double saved;
	bool hasSaved;
	DynString key;

	if (!PartPriceParse(this->price, priceListCostData.low,
	                    priceListCostData.high, &price)) {
		return;
	}

	DynStringMalloc(&key, 80);
	FormatKey(&key, this);

	hasSaved = wPrefGetFloat(PRICELIST_SECTION, DynStringToCStr(&key),
	                         &saved, 0.0);
	if (PartPriceNeedsSave(price, hasSaved)) {
		wPrefSetFloat(PRICELIST_SECTION,
		              DynStringToCStr(&key),
		              price);
	}

	DynStringFree(&key);
}

/**
 * Iterate over parts list and save prices.
 *
 */

static void PriceListSave(void)
{
	unsigned rows = PartListStoreCount(liststore);

	for (unsigned int i = 0; i < rows; i++) {
		Part thisPart;

		if (PartListStoreGetPart(liststore, i, &thisPart)) {
			SavePrice(&thisPart);
		}
		PartListStoreFreePart(&thisPart);
	}
}

static void
FlexSaveCost(const char* scale)
{
	DynString section;

	DynStringMalloc(&section, 80);
	DynStringPrintf(&section, "price list %s", curScaleName);

	wPrefSetFloat(DynStringToCStr(&section),
	              FLEXTRACKLENGTH, priceListFlexLengthV);
	wPrefSetFloat(DynStringToCStr(&section),
	              FLEXTRACKCOST, priceListFlexCostV);

	DynStringFree(&section);
}


static void PriceListOk( const void * action )
{
	/* Done acts on button press, before focus leaves a price cell still
	 * being edited: move focus first so that edit is committed (see
	 * wlibTreeViewEditingCanceled), then fetch the flex fields. */
	wControlSetFocus( (wControl_p)priceListPG.okB );

	/* that edit may have been invalid: then keep the dialog open, Done is
	 * disabled now */
	if (!PriceListIsValid()) {
		FormDialogOkActive(&priceListPG, false);
		return;
	}
	FormFetchData( &priceListPG );

	PriceListSave();
	FlexSaveCost(curScaleName);

	wHide( priceListW );
}

static void
ReadPrice(Part *this, double *price)
{
	DynString key;
	DynStringMalloc(&key, 80);

	FormatKey(&key, this);
	wPrefGetFloat(PRICELIST_SECTION,
	              DynStringToCStr(&key),
	              price,
	              0.0);

	DynStringFree(&key);
}


/**
 * Format part data and add to the list.
 *
 * \param title
 */

static void
AddPartToList(char *title)
{
	Part *thisPart = MyMalloc(sizeof(Part));
	char* copyOfTitle = MyStrdup(title);
	char* nextToken = NULL;

	double price;
	DynString formattedPrice;
	DynStringMalloc(&formattedPrice, 16);

	// if first token is empty, no manufacturer wasspecified, start tokenizing with next word
	if (*copyOfTitle == '\t') {
		// no manufacturer
		thisPart->manufacturer = "";
		nextToken = copyOfTitle;
	} else {
		// manufacturer specified
		thisPart->manufacturer = strtok(copyOfTitle, "\t");
	}
	thisPart->description = strtok(nextToken, "\t");
	thisPart->partno = strtok(NULL, "\t");
	thisPart->is_invalid = false;

	ReadPrice(thisPart, &price);
	FormatPrice(&formattedPrice, price);

	thisPart->price = DynStringToCStr(&formattedPrice);

	PartListStoreAddPart(liststore, thisPart);

	DynStringFree(&formattedPrice);
	MyFree(copyOfTitle);
	MyFree(thisPart);
}

static void
TurnoutList(SCALEINX_T scale)
{
	for (int inx = 0; inx < turnoutInfo_da.cnt; inx++) {
		turnoutInfo_t* to;

		to = turnoutInfo(inx);
		if (IsParamValid(to->paramFileIndex) &&
		    to->segCnt > 0 &&
		    (FIT_NONE != CompatibleScale(FIT_TURNOUT, to->scaleInx, scale))) {
			AddPartToList(to->title);
		}
	}
}

static void
StructureList(SCALEINX_T scale )
{
	for (int inx = 0; inx < structureInfo_da.cnt; inx++) {
		turnoutInfo_t* to;

		to = structureInfo(inx);
		if (IsParamValid(to->paramFileIndex) &&
		    to->segCnt > 0 &&
		    (FIT_NONE != CompatibleScale(FIT_STRUCTURE, to->scaleInx, scale)) &&
		    to->segCnt != 0) {

			AddPartToList(to->title);
		}
	}
}

static void
FlexGetCost(const char* scale)
{
	DynString section;

	DynStringMalloc(&section, 80);
	DynStringPrintf(&section, "price list %s", curScaleName);

	wPrefGetFloat(DynStringToCStr(&section),
	              FLEXTRACKLENGTH, &priceListFlexLengthV, 0.0);
	wPrefGetFloat(DynStringToCStr(&section),
	              FLEXTRACKCOST, &priceListFlexCostV, 0.0);

	FormLoadControls(&priceListPG);

	DynStringFree(&section);
}

/**
 * Fill the list with the parts of the current scale. On a scale change, also
 * read that scale's flex track values.
 *
 * \param changes IN CHANGE_SCALE and/or CHANGE_PARAMS
 */
static void
PriceListFill( long changes )
{
	PartListStoreClear(liststore);

	TurnoutList(GetLayoutCurScale());
	StructureList(GetLayoutCurScale());

	if (changes & CHANGE_SCALE) {
		FlexGetCost(curScaleName);
	}

	FormDialogOkActive(&priceListPG, PriceListIsValid());
}

/**
 * Change notification: refill the list while the dialog is open.
 */
static void
PriceListChange( long changes )
{
	if ((changes & (CHANGE_SCALE|CHANGE_PARAMS)) == 0 ||
	    priceListW == NULL || !wWinIsVisible( priceListW ) ) {
		return;
	}

	PriceListFill( changes );
}


static wBool_t
PriceListDlgUpdate(
        paramGroup_cp pg,
        int inx,
        void * valueP )
{
	paramData_p field = priceListPLs+inx;
	bool valid=true;

	switch( inx ) {
	case I_PRICELSFLEXCOST:
		valid = FormFloatRangeCheck(field, priceListFlexCostV);
		break;
	case I_PRICELSFLEXLEN:
		valid = FormFloatRangeCheck(field, priceListFlexLengthV);
		break;
	default:
		break;
	}

	FormDialogOkActive(pg, valid && PriceListIsValid());

	return(valid);
}


static void
DoPriceList( void * junk )
{
	if (priceListW == NULL) {
		priceListW = FormCreateDialog( &priceListPG, NULL,
		                               _("Done"), PriceListOk,
		                               _("Cancel"), FormCancel_Current,
		                               TRUE, F_RESIZE, PriceListDlgUpdate );

		liststore = PartListStoreNew(NULL, PRICECOLUMN_RENDERER, PriceEdited);
		// connect list to liststore
		PartListAddToListbox(priceListPLs[I_PRICELSLIST].control, liststore);
	}

	PriceListFill( CHANGE_SCALE|CHANGE_PARAMS );

	wShow(priceListW);
}


EXPORT addButtonCallBack_t PriceListInit( void )
{
	FormRegister( &priceListPG );
	RegisterChangeNotification( PriceListChange );
	return &DoPriceList;
}
