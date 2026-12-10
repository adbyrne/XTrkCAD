/** \file savefiletest.c
 * Unit tests for savefile.c: replacing a file in one step and keeping the
 * previous version (Development Issues #125). The Windows cases test
 * ReplaceFile() and MoveFileEx(), which nothing else runs: a read-only file,
 * a file another program holds open, a name in the system code page.
 */

#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <setjmp.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <cmocka.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "savefile.h"

/* SAVEFILETEST_DIR: a folder in the build directory (CMakeLists.txt) */
#define DIR SAVEFILETEST_DIR
#define TARGET DIR "/layout.xtc"
#define TEMP DIR "/layout.xtc.tmp"
#define BACKUP DIR "/layout.xtc.bak"

/**
 * Create or truncate \a path for writing, with an explicit mode instead of
 * fopen()'s umask-only default (CodeQL cpp/world-writable-file-creation).
 */
static FILE * TestCreate( const char * path )
{
#ifdef _WIN32
	int fd = _open( path, _O_CREAT | _O_WRONLY | _O_TRUNC | _O_BINARY,
	                _S_IREAD | _S_IWRITE );
	return fd < 0 ? NULL : _fdopen( fd, "wb" );
#else
	int fd = open( path, O_CREAT | O_WRONLY | O_TRUNC, 0644 );
	return fd < 0 ? NULL : fdopen( fd, "wb" );
#endif
}

/** Write \a text to \a path. */
static void WriteText( const char * path, const char * text )
{
	FILE * f = TestCreate( path );
	assert_non_null( f );
	assert_int_equal( fputs( text, f ) >= 0, 1 );
	assert_int_equal( fclose( f ), 0 );
}

/** Whether \a path holds exactly \a text. */
static int HasText( const char * path, const char * text )
{
	char buffer[256];
	size_t n;
	FILE * f = fopen( path, "rb" );
	if ( f == NULL ) {
		return 0;
	}
	n = fread( buffer, 1, sizeof buffer - 1, f );
	fclose( f );
	buffer[n] = '\0';
	return strcmp( buffer, text ) == 0;
}

/** Whether \a path exists. */
static int Exists( const char * path )
{
	struct stat st;
	return stat( path, &st ) == 0;
}

/** Remove the test files, as the previous test or run may have left them. */
static int Clean( void ** state )
{
	(void)state;
#ifdef _WIN32
	SetFileAttributesA( TARGET, FILE_ATTRIBUTE_NORMAL );
	_mkdir( DIR );
#else
	mkdir( DIR, 0755 );
#endif
	remove( TARGET );
	remove( TEMP );
	remove( BACKUP );
	return 0;
}

static void SiblingName( void ** state )
{
	char * name = SaveFileSibling( "a/b.xtc", ".tmp" );
	(void)state;
	assert_string_equal( name, "a/b.xtc.tmp" );
	free( name );
}

/** A file that doesn't exist yet: moved into place, no backup. */
static void ReplaceNew( void ** state )
{
	(void)state;
	WriteText( TEMP, "new" );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), 0 );
	assert_true( HasText( TARGET, "new" ) );
	assert_false( Exists( TEMP ) );
	assert_false( Exists( BACKUP ) );
}

/** An existing file: replaced, the old version kept as the backup. */
static void ReplaceKeepsBackup( void ** state )
{
	(void)state;
	WriteText( TARGET, "old" );
	WriteText( TEMP, "new" );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), 0 );
	assert_true( HasText( TARGET, "new" ) );
	assert_true( HasText( BACKUP, "old" ) );
	assert_false( Exists( TEMP ) );
}

/** An older backup is replaced by the version just before. */
static void ReplaceOlderBackup( void ** state )
{
	(void)state;
	WriteText( BACKUP, "oldest" );
	WriteText( TARGET, "old" );
	WriteText( TEMP, "new" );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), 0 );
	assert_true( HasText( TARGET, "new" ) );
	assert_true( HasText( BACKUP, "old" ) );
}

/** Without a backup name no backup is made. */
static void ReplaceNoBackup( void ** state )
{
	(void)state;
	WriteText( TARGET, "old" );
	WriteText( TEMP, "new" );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, NULL ), 0 );
	assert_true( HasText( TARGET, "new" ) );
	assert_false( Exists( BACKUP ) );
}

/** A replacement that isn't there fails and leaves the file alone. */
static void ReplaceMissingTemp( void ** state )
{
	(void)state;
	WriteText( TARGET, "old" );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), -1 );
	assert_true( HasText( TARGET, "old" ) );
}

/** SaveFileSync() writes what is buffered. */
static void SyncFile( void ** state )
{
	FILE * f = TestCreate( TEMP );
	(void)state;
	assert_non_null( f );
	fputs( "synced", f );
	assert_int_equal( SaveFileSync( f ), 0 );
	assert_true( HasText( TEMP, "synced" ) );
	fclose( f );
}

#ifdef _WIN32
/** A read-only file isn't replaced, and nothing is lost. */
static void ReplaceReadOnly( void ** state )
{
	(void)state;
	WriteText( TARGET, "old" );
	WriteText( TEMP, "new" );
	assert_true( SetFileAttributesA( TARGET, FILE_ATTRIBUTE_READONLY ) );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), -1 );
	assert_int_equal( errno, EACCES );
	SetFileAttributesA( TARGET, FILE_ATTRIBUTE_NORMAL );
	assert_true( HasText( TARGET, "old" ) );
	assert_true( HasText( TEMP, "new" ) );
}

/**
 * A file another program holds open without allowing it to be deleted (an
 * editor, a virus scanner) isn't replaced, and stays under its own name.
 */
static void ReplaceHeldOpen( void ** state )
{
	HANDLE h;
	(void)state;
	WriteText( TARGET, "old" );
	WriteText( TEMP, "new" );
	h = CreateFileA( TARGET, GENERIC_READ, FILE_SHARE_READ, NULL,
	                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
	assert_true( h != INVALID_HANDLE_VALUE );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), -1 );
	CloseHandle( h );
	assert_true( HasText( TARGET, "old" ) );
	assert_true( HasText( TEMP, "new" ) );
}

/** A file name with a letter outside ASCII, in the system code page. */
static void ReplaceCodePageName( void ** state )
{
	// u-umlaut in cp1252, the code page of the CI runners
	const char * target = DIR "/M\xFCller.xtc";
	const char * temp = DIR "/M\xFCller.xtc.tmp";
	const char * backup = DIR "/M\xFCller.xtc.bak";
	FILE * f = TestCreate( target );
	(void)state;
	if ( f == NULL ) {
		skip();                 // not a name in this code page
	}
	fputs( "old", f );
	fclose( f );
	WriteText( temp, "new" );
	assert_int_equal( SaveFileReplace( temp, target, backup ), 0 );
	assert_true( HasText( target, "new" ) );
	assert_true( HasText( backup, "old" ) );
	remove( target );
	remove( backup );
}
#else
/** The new file gets the permissions of the one it replaces. */
static void ReplaceKeepsMode( void ** state )
{
	struct stat st;
	(void)state;
	WriteText( TARGET, "old" );
	chmod( TARGET, 0640 );
	WriteText( TEMP, "new" );
	chmod( TEMP, 0600 );
	assert_int_equal( SaveFileReplace( TEMP, TARGET, BACKUP ), 0 );
	assert_int_equal( stat( TARGET, &st ), 0 );
	assert_int_equal( st.st_mode & 0777, 0640 );
}

/** A link stands for the file it points to; a dangling one for itself. */
static void TargetOfLink( void ** state )
{
	char * target;
	char * real;
	(void)state;
	WriteText( TARGET, "old" );
	remove( DIR "/link.xtc" );
	assert_int_equal( symlink( "layout.xtc", DIR "/link.xtc" ), 0 );
	target = SaveFileTarget( DIR "/link.xtc" );
	real = realpath( TARGET, NULL );
	assert_string_equal( target, real );
	free( target );
	free( real );
	remove( DIR "/link.xtc" );

	assert_int_equal( symlink( "missing.xtc", DIR "/link.xtc" ), 0 );
	target = SaveFileTarget( DIR "/link.xtc" );
	assert_string_equal( target, DIR "/link.xtc" );
	free( target );
	remove( DIR "/link.xtc" );

	target = SaveFileTarget( TARGET );
	assert_string_equal( target, TARGET );
	free( target );
}
#endif

int main( void )
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test( SiblingName ),
		cmocka_unit_test_setup( ReplaceNew, Clean ),
		cmocka_unit_test_setup( ReplaceKeepsBackup, Clean ),
		cmocka_unit_test_setup( ReplaceOlderBackup, Clean ),
		cmocka_unit_test_setup( ReplaceNoBackup, Clean ),
		cmocka_unit_test_setup( ReplaceMissingTemp, Clean ),
		cmocka_unit_test_setup( SyncFile, Clean ),
#ifdef _WIN32
		cmocka_unit_test_setup( ReplaceReadOnly, Clean ),
		cmocka_unit_test_setup( ReplaceHeldOpen, Clean ),
		cmocka_unit_test_setup( ReplaceCodePageName, Clean ),
#else
		cmocka_unit_test_setup( ReplaceKeepsMode, Clean ),
		cmocka_unit_test_setup( TargetOfLink, Clean ),
#endif
	};
	return cmocka_run_group_tests( tests, NULL, Clean );
}
