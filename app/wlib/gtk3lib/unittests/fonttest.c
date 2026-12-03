/** \file fonttest.c
 * Unit tests for the text layouts in font.c.
 *
 * wlibFontCreatePangoLayout() makes the layout every string is drawn and
 * measured with, and wlibFontDestroyPangoLayout() has to free it. It used to
 * call g_object_ref_sink() first, which on a PangoLayout (not a floating
 * object) adds a reference, so the layout was never freed: every string
 * drawn leaked one. The test watches the layout with a weak pointer, which
 * GObject clears when the object is finalized.
 *
 * It needs no display: the layout is made for a cairo image surface.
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
#include <cmocka.h>

/* font.c is included, so the test links only GTK */
#include "../font.c"

/* What font.c calls from the rest of wlib */
char *wlibConvertInput(const char *inString)
{
	return (char *)inString;
}

char *wPrefGetStringBasic(const char *section, const char *name)
{
	(void)section;
	(void)name;
	return NULL;
}

void wPrefSetString(const char *section, const char *name, const char *value)
{
	(void)section;
	(void)name;
	(void)value;
}

static cairo_surface_t *surface;
static cairo_t *cairo;

static int Setup(void **state)
{
	(void)state;
	surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 100);
	cairo = cairo_create(surface);
	return 0;
}

static int Teardown(void **state)
{
	(void)state;
	cairo_destroy(cairo);
	cairo_surface_destroy(surface);
	return 0;
}

static PangoLayout *NewLayout(const char *text)
{
	wDrawPix_t width, height, ascent, descent, baseline;
	PangoLayout *layout = wlibFontCreatePangoLayout(NULL, cairo, NULL, 12.0,
	                      text, &width, &height, &ascent, &descent, &baseline);
	assert_non_null(layout);
	assert_true(width > 0);
	assert_true(height > 0);
	return layout;
}

/* The layout is finalized when it is destroyed */
static void DestroyFreesLayout(void **state)
{
	(void)state;
	PangoLayout *layout = NewLayout("Test");
	g_object_add_weak_pointer(G_OBJECT(layout), (gpointer *)&layout);
	wlibFontDestroyPangoLayout(layout);
	assert_null(layout);
}

/* So is every one of many, as when a layout is redrawn */
static void DestroyFreesEach(void **state)
{
	(void)state;
	for (int i = 0; i < 100; i++) {
		PangoLayout *layout = NewLayout("Station");
		g_object_add_weak_pointer(G_OBJECT(layout), (gpointer *)&layout);
		wlibFontDestroyPangoLayout(layout);
		assert_null(layout);
	}
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(DestroyFreesLayout),
		cmocka_unit_test(DestroyFreesEach),
	};
	return cmocka_run_group_tests(tests, Setup, Teardown);
}
