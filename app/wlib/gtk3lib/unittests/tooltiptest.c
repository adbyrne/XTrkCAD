/** \file tooltiptest.c
* Unit tests for the tooltip lookup, tooltip.c: wTooltipFind() and the list
* of tooltips nothing asked for (-d unusedhints=1, Development Issues #123).
*
* tooltip.c is linked alone, with a main() of its own: no GTK application and
* no display, so the sanitizer job checks it for leaks.
*/

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>

#include <cmocka.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "wlib.h"
#include "../gtkint.h"

/* wlibAddTooltip() converts the text it shows; the lookup doesn't */
char * wlibConvertInput( const char * inString )
{
	return ( char * )inString;
}

/* sorted by name, as the generated table is: the lookup is a binary search */
static wTooltip_t table[] = {
	{ "alpha", "Alpha tip" },
	{ "beta", "Beta tip" },
	{ "delta", "Delta tip" },
	{ "gamma", "Gamma tip" },
	{ NULL, NULL }
};

static int Setup( void **state )
{
	(void)state;
	wInitTooltip( table, 4 );
	return 0;
}

static int Teardown( void **state )
{
	(void)state;
	wTooltipTrackUnused( FALSE );
	return 0;
}

static void FindReturnsTheText( void **state )
{
	(void)state;
	assert_string_equal( wTooltipFind( "alpha" ), "Alpha tip" );
	assert_string_equal( wTooltipFind( "gamma" ), "Gamma tip" );
	assert_null( wTooltipFind( "epsilon" ) );
	assert_null( wTooltipFind( "" ) );
}

static void UnusedListsWhatWasNeverFound( void **state )
{
	(void)state;
	wTooltipTrackUnused( TRUE );
	wTooltipFind( "beta" );
	wTooltipFind( "beta" );
	wTooltipFind( "gamma" );
	wTooltipFind( "epsilon" );      // not in the table: changes nothing
	assert_int_equal( wTooltipListUnused(), 2 );    // alpha, delta
}

static void TrackingStartsAfresh( void **state )
{
	(void)state;
	wTooltipTrackUnused( TRUE );
	wTooltipFind( "alpha" );
	wTooltipTrackUnused( TRUE );    // forgets what was found before
	assert_int_equal( wTooltipListUnused(), 4 );
}

static void NotTrackingListsNothing( void **state )
{
	(void)state;
	wTooltipFind( "alpha" );
	assert_int_equal( wTooltipListUnused(), 0 );
}

static void EmptyTable( void **state )
{
	(void)state;
	wInitTooltip( NULL, 0 );
	wTooltipTrackUnused( TRUE );
	assert_null( wTooltipFind( "alpha" ) );
	assert_int_equal( wTooltipListUnused(), 0 );
}

int main( void )
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test_setup_teardown( FindReturnsTheText, Setup, Teardown ),
		cmocka_unit_test_setup_teardown( UnusedListsWhatWasNeverFound, Setup,
		Teardown ),
		cmocka_unit_test_setup_teardown( TrackingStartsAfresh, Setup, Teardown ),
		cmocka_unit_test_setup_teardown( NotTrackingListsNothing, Setup,
		Teardown ),
		cmocka_unit_test_setup_teardown( EmptyTable, Setup, Teardown ),
	};

	return cmocka_run_group_tests( tests, NULL, NULL );
}
