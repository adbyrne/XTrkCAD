/**
 * \file   partprice.c
 * \brief  Checking the prices entered in the price list
 */

/*  XTrackCad - Model Railroad CAD
 *  Copyright (C) 2005, 2026 Dave Bullis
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

#include <errno.h>
#include <stdlib.h>

#include <parts.h>

/**
 * Read a price the user typed. The text must be a number and nothing else,
 * between \a low and \a high.
 *
 * \param text IN the text entered
 * \param low IN lowest valid price
 * \param high IN highest valid price
 * \param price OUT the price, 0.0 if the text isn't a valid price
 * \return true if the text is a valid price
 */
bool PartPriceParse(const char* text, double low, double high, double* price)
{
	char* end;
	double result;

	*price = 0.0;
	if (text == NULL) {
		return(false);
	}

	errno = 0;
	result = strtod(text, &end);
	// written this way round so that NaN fails too
	if (end == text || *end != '\0' || errno != 0 ||
	    !(result >= low && result <= high)) {
		return(false);
	}

	*price = result;
	return(true);
}

/**
 * Whether a price has to be written to the preferences. A price of 0 means
 * no price: it is only written to replace a price saved before.
 *
 * \param price IN the price
 * \param hasSavedPrice IN true if a price for the part is saved already
 * \return true if the price has to be written
 */
bool PartPriceNeedsSave(double price, bool hasSavedPrice)
{
	return(price != 0.0 || hasSavedPrice);
}
