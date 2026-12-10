/** \file savefile.c
 * Replace a file in one step, keeping the previous version (Development
 * Issues #125).
 *
 * A save writes the new version to a temporary file next to the file it
 * replaces, then SaveFileReplace() puts it in place: the file holds either
 * the old version or the new one, never a part of one, and the old version
 * is kept as a backup. Opening the file with fopen("w") instead empties it
 * first, so a full disk or a crash during the save loses it.
 *
 * The file names are in the system code page on Windows, as everywhere in
 * the program (common.h), so the Windows calls are the A versions.
 */

/*  XTrkCad - Model Railroad CAD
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
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "savefile.h"

/**
 * The file a save to \a path has to replace: \a path itself, or, if it is a
 * symbolic link, the file the link points to, so the link stays a link. A
 * link to a file that doesn't exist yet is replaced itself. Windows: always
 * \a path.
 *
 * \param path IN the file the user saves to
 * \return the file to replace, to be freed with free()
 */
char * SaveFileTarget( const char * path )
{
#ifndef _WIN32
	struct stat st;
	if ( lstat( path, &st ) == 0 && S_ISLNK( st.st_mode ) ) {
		char * real = realpath( path, NULL );
		if ( real ) {
			return real;
		}
	}
#endif
	return strdup( path );
}

/**
 * The name of a file next to \a target: \a target followed by \a suffix,
 * such as ".tmp" or ".bak". In the same folder, as a rename across file
 * systems fails.
 *
 * \param target IN the file
 * \param suffix IN what to append
 * \return the name, to be freed with free(), or NULL if out of memory
 */
char * SaveFileSibling( const char * target, const char * suffix )
{
	size_t len = strlen( target ) + strlen( suffix ) + 1;
	char * name = malloc( len );
	if ( name ) {
		snprintf( name, len, "%s%s", target, suffix );
	}
	return name;
}

/**
 * Write what \a f buffers to the disk, so a crash just after the file is
 * put in place can't leave it empty.
 *
 * \param f IN the file being written
 * \return 0, or -1 with errno set
 */
int SaveFileSync( FILE * f )
{
	if ( fflush( f ) != 0 ) {
		return -1;
	}
#ifdef _WIN32
	return _commit( _fileno( f ) );
#else
	return fsync( fileno( f ) );
#endif
}

#ifdef _WIN32
/** Set errno from the last Windows error. */
static void SaveFileErrno( void )
{
	switch ( GetLastError() ) {
	case ERROR_FILE_NOT_FOUND:
	case ERROR_PATH_NOT_FOUND:
		errno = ENOENT;
		break;
	case ERROR_ACCESS_DENIED:
	case ERROR_SHARING_VIOLATION:
	case ERROR_LOCK_VIOLATION:
	case ERROR_WRITE_PROTECT:
		errno = EACCES;
		break;
	case ERROR_DISK_FULL:
	case ERROR_HANDLE_DISK_FULL:
		errno = ENOSPC;
		break;
	default:
		errno = EIO;
		break;
	}
}
#else
/**
 * Copy \a from to \a to, for a backup where a hard link can't be made.
 *
 * \return 0, or -1 with errno set and \a to removed
 */
static int SaveFileCopy( const char * from, const char * to )
{
	char buffer[8192];
	size_t n;
	int err = 0;
	FILE * in = fopen( from, "rb" );
	FILE * out;
	if ( in == NULL ) {
		return -1;
	}
	// An explicit mode, not fopen()'s umask-only default, as
	// FOpenWriteRestricted() (CodeQL cpp/world-writable-file-creation)
	int fd = open( to, O_CREAT | O_WRONLY | O_TRUNC, 0644 );
	out = fd < 0 ? NULL : fdopen( fd, "wb" );
	if ( out == NULL ) {
		err = errno;
		if ( fd >= 0 ) {
			close( fd );
		}
		fclose( in );
		errno = err;
		return -1;
	}
	while ( ( n = fread( buffer, 1, sizeof buffer, in ) ) > 0 ) {
		if ( fwrite( buffer, 1, n, out ) != n ) {
			err = errno ? errno : EIO;
			break;
		}
	}
	if ( err == 0 && ferror( in ) ) {
		err = errno ? errno : EIO;
	}
	fclose( in );
	if ( fclose( out ) != 0 && err == 0 ) {
		err = errno ? errno : EIO;
	}
	if ( err ) {
		remove( to );
		errno = err;
		return -1;
	}
	return 0;
}
#endif

/**
 * Put \a temp in place of \a target in one step. If \a target exists, the
 * new file gets its permissions, and with \a backup it is kept under that
 * name, replacing an older backup. If anything fails, \a target is as it was
 * and \a temp is still there, for the caller to remove; the backup may
 * then already be a copy of \a target.
 *
 * POSIX: the backup is a hard link to \a target (a copy where the file
 * system has none), then rename() replaces \a target. Windows: ReplaceFile()
 * does both and keeps the file's attributes and access rights; a new file is
 * moved into place with MoveFileEx().
 *
 * \param temp IN the complete new version, next to \a target
 * \param target IN the file to replace, from SaveFileTarget()
 * \param backup IN the name for the previous version, or NULL for none
 * \return 0, or -1 with errno set
 */
int SaveFileReplace( const char * temp, const char * target,
                     const char * backup )
{
#ifdef _WIN32
	if ( GetFileAttributesA( target ) == INVALID_FILE_ATTRIBUTES ) {
		if ( !MoveFileExA( temp, target,
		                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH ) ) {
			SaveFileErrno();
			return -1;
		}
		return 0;
	}
	if ( !ReplaceFileA( target, temp, backup, REPLACEFILE_IGNORE_MERGE_ERRORS,
	                    NULL, NULL ) ) {
		DWORD error = GetLastError();
		if ( error == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 && backup ) {
			// The old file is already under the backup name: put it back
			MoveFileExA( backup, target, MOVEFILE_REPLACE_EXISTING );
		}
		SetLastError( error );
		SaveFileErrno();
		return -1;
	}
	return 0;
#else
	struct stat st;
	if ( stat( target, &st ) == 0 ) {
		// As fopen("w") on the old file would have kept them
		chmod( temp, st.st_mode & 07777 );
		if ( backup ) {
			remove( backup );
			if ( link( target, backup ) != 0
			     && SaveFileCopy( target, backup ) != 0 ) {
				return -1;
			}
		}
	}
	return rename( temp, target );
#endif
}
