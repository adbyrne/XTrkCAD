/** \file fileio.c
 * Loading and saving files. Handles trackplans, XTrackCAD exports and cut/paste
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

#include <ctype.h>
#include <cJSON.h>

#include "archive.h"
#include "common.h"
#include "compound.h"
#include "cselect.h"
#include "cundo.h"
#include "custom.h"
#include "directory.h"
#include "draw.h"
#include "fileio.h"
#include "fcntl.h"
#include "layout.h"
#include "manifest.h"
#include "misc.h"
#include "note.h"
#include "include/notenames.h"
#include "include/paramfile.h"
#include "include/paramfilelist.h"
#include "paths.h"
#include "savefile.h"
#include "scale.h"
#include "include/stringxtc.h"
#include "include/utf8convert.h"
#include "track.h"
#include "version.h"
#include "dynstring.h"
#include "common-ui.h"
#include "ctrain.h"
#include "form.h"


#define COPYBLOCKSIZE	1024

EXPORT const char * workingDir;
EXPORT const char * libDir;

EXPORT char * clipBoardN;
static coOrd paste_offset, cursor_offset;

EXPORT wBool_t bReadOnly = FALSE;

/** @logcmd @showrefby `timereadfile=n` `fileio.c` */
static int log_timereadfile = 0;

#ifdef WINDOWS
#define rename( F1, F2 ) Copyfile( F1, F2 )
#endif

/** The fault LayoutSaveTest() has the next saves run into */
static enum saveTestFault_e saveTestFault = SAVE_FAULT_NONE;

/**
 * Whether the save test wants a save to fail with \a fault here. Always
 * FALSE outside -Tsave:.
 *
 * \param fault IN the fault the caller can produce
 * \return TRUE if the caller has to fail as if \a fault had happened
 */
EXPORT BOOL_T SaveTestFault( enum saveTestFault_e fault )
{
	return fault != SAVE_FAULT_NONE && saveTestFault == fault;
}

/**
 * The layout file as XTrkCAD last loaded or saved it (Development Issues
 * #130): its size and a hash of its contents. File > Revert compares it with
 * the file on disk, so it can warn when another program (the MCP server,
 * another XTrkCAD) has changed the file since: Revert can't go back to the
 * state the user saved then. Not valid when nothing is known about the file,
 * as after a checkpoint was restored.
 */
static struct {
	BOOL_T valid;
	long long size;
	unsigned long long hash;
} layoutFileStamp;

/**
 * Read a file's size and the FNV-1a hash of its contents. A hash, not the
 * modification time: that may only count seconds, and a program that writes
 * the file within the same second as XTrkCAD would go unnoticed.
 *
 * \param path IN the file
 * \param size OUT its size in bytes
 * \param hash OUT the hash of its contents
 *
eturn FALSE if the file can't be read
 */
static BOOL_T ReadLayoutFileStamp( const char * path, long long * size,
                                   unsigned long long * hash )
{
	unsigned char buf[8192];
	unsigned long long h = 14695981039346656037ULL;
	long long len = 0;
	size_t n;
	BOOL_T ok;
	FILE * f = fopen( path, "rb" );

	if ( f == NULL ) {
		return FALSE;
	}
	while ( ( n = fread( buf, 1, sizeof buf, f ) ) > 0 ) {
		for ( size_t i = 0; i < n; i++ ) {
			h ^= buf[i];
			h *= 1099511628211ULL;
		}
		len += (long long)n;
	}
	ok = !ferror( f );
	fclose( f );
	*size = len;
	*hash = h;
	return ok;
}

/**
 * Remember the layout file as it is now, after it was loaded or saved.
 *
 * \param path IN the layout file; NULL or "" forgets it
 */
static void RememberLayoutFile( const char * path )
{
	layoutFileStamp.valid = path && path[0]
	                        && ReadLayoutFileStamp( path, &layoutFileStamp.size,
	                                &layoutFileStamp.hash );
}

/**
 * Whether the layout file was changed by another program since XTrkCAD
 * last loaded or saved it.
 *
 * \param path IN the layout file
 *
eturn TRUE if it differs, or can't be read any more
 */
static BOOL_T LayoutFileChangedOnDisk( const char * path )
{
	long long size;
	unsigned long long hash;

	if ( !layoutFileStamp.valid ) {
		return FALSE;
	}
	if ( !ReadLayoutFileStamp( path, &size, &hash ) ) {
		return TRUE;
	}
	return size != layoutFileStamp.size || hash != layoutFileStamp.hash;
}

/**
 * Create or truncate a file for writing with an explicit mode, owner read
 * and write, instead of leaving it all to the umask as fopen() does
 * (CodeQL cpp/world-writable-file-creation). As FOpenRestricted() in
 * genmessages.c.
 *
 * \param path IN the file
 * \return the open file, or NULL
 */
EXPORT FILE * FOpenWriteRestricted( const char * path )
{
#ifdef WINDOWS
	int fd = _open( path, _O_CREAT | _O_WRONLY | _O_TRUNC,
	                _S_IREAD | _S_IWRITE );
	return fd < 0 ? NULL : _fdopen( fd, "w" );
#else
	int fd = open( path, O_CREAT | O_WRONLY | O_TRUNC, 0644 );
	return fd < 0 ? NULL : fdopen( fd, "w" );
#endif
}

/**
 * As FOpenWriteRestricted(), but for binary data: on Windows a file opened
 * in text mode writes every 0x0A as 0x0D 0x0A.
 *
 * \param path IN the file
 * \return the open file, or NULL
 */
EXPORT FILE * FOpenWriteRestrictedBinary( const char * path )
{
#ifdef WINDOWS
	int fd = _open( path, _O_CREAT | _O_WRONLY | _O_TRUNC | _O_BINARY,
	                _S_IREAD | _S_IWRITE );
	return fd < 0 ? NULL : _fdopen( fd, "wb" );
#else
	int fd = open( path, O_CREAT | O_WRONLY | O_TRUNC, 0644 );
	return fd < 0 ? NULL : fdopen( fd, "wb" );
#endif
}

/**
 * Open a file for appending, creating it with the same explicit mode as
 * FOpenWriteRestricted(), instead of fopen()'s umask-only default.
 *
 * \param path IN the file
 * \return the open file, or NULL
 */
EXPORT FILE * FOpenAppendRestricted( const char * path )
{
#ifdef WINDOWS
	int fd = _open( path, _O_CREAT | _O_WRONLY | _O_APPEND,
	                _S_IREAD | _S_IWRITE );
	return fd < 0 ? NULL : _fdopen( fd, "a" );
#else
	int fd = open( path, O_CREAT | O_WRONLY | O_APPEND, 0644 );
	return fd < 0 ? NULL : fdopen( fd, "a" );
#endif
}

/**
 * Copy a file byte by byte. If the copy fails, the incomplete destination is
 * removed.
 *
 * \param fn1 IN source file
 * \param fn2 IN destination file
 * \return 0 on success or if the source can't be opened, -1 on error with
 * errno set
 */
EXPORT int Copyfile( const char * fn1, const char * fn2 )
{
	FILE *f1, *f2;
	size_t size;
	int err = 0;

	f1 = fopen( fn1, "rb" );
	if ( f1 == NULL ) {
		return 0;
	}
	f2 = fopen( fn2, "wb" );
	if ( f2 == NULL ) {
		fclose( f1 );
		return -1;
	}
	while ( (size=fread( message, 1, sizeof message, f1 )) > 0 ) {
		if ( fwrite( message, 1, size, f2 ) != size ) {
			err = errno ? errno : EIO;
			break;
		}
	}
	if ( err == 0 && ferror( f1 ) ) {
		err = errno ? errno : EIO;
	}
	fclose( f1 );
	if ( fclose( f2 ) != 0 && err == 0 ) {
		err = errno ? errno : EIO;
	}
	if ( err != 0 ) {
		remove( fn2 );
		errno = err;
		return -1;
	}
	return 0;
}


/****************************************************************************
 *
 * PARAM FILE INPUT
 *
 */

EXPORT FILE * paramFile = NULL;
char *paramFileName;
EXPORT wIndex_t paramLineNum = 0;
EXPORT char paramLine[STR_HUGE_SIZE];
EXPORT char * curContents;
EXPORT char * curSubContents;

#define PARAM_DEMO (-1)

#define RECENT_FILE_SECTION "recentfiles"
#define RECENT_FILE_KEY "file"

EXPORT dynArr_t paramProc_da;


/* GetNextLine(), IsEND() and ReadMultilineText() are in filelines.c. */

/* InputError() moved to getargs.c (2026-07-11) -- see that file for why. */

EXPORT void SyntaxError(
        char * event,
        wIndex_t actual,
        wIndex_t expected )
{
	InputError( _("%s scan returned %d (expected %d)"),
	            TRUE, event, actual, expected );
}


/* GetArgs() moved to getargs.c (2026-07-11) -- see that file for why. */



EXPORT wBool_t ParseRoomSize(
        char * s,
        coOrd * roomSizeRet )
{
	coOrd size;
	char *cp;

	size.x = strtod( s, &cp );
	if (cp != s) {
		s = cp;
		while (isspace((unsigned char)*s)) { s++; }
		if (*s == 'x' || *s == 'X') {
			size.y = strtod( ++s, &cp );
			if (cp != s) {
				*roomSizeRet = size;
				return TRUE;
			}
		}
	}
	return FALSE;
}

/**
 * Parameter file parser definitions
 *
 * \param[in] name command
 * \param[in] proc function for reading the parameter definition
 */
EXPORT void AddParam(
        char * name,
        readParam_t proc)
{
	DYNARR_APPEND( paramProc_t, paramProc_da, 10 );
	paramProc(paramProc_da.cnt-1).name = name;
	paramProc(paramProc_da.cnt-1).proc = proc;
}

EXPORT char * PutTitle( char * cp )
{
	static char *title;
	char * tp;
	size_t cnt = strlen(cp) * 2 + 3;		// add 3 for quotes and terminating \0

	if (!title) {
		title = MyMalloc(cnt);
	} else {
		title = MyRealloc(title, cnt);
	}

	tp = title;

	while (*cp ) {
		if (*cp == '\"') {
			*tp++ = '\"';
			*tp++ = '\"';
		} else {
			*tp++ = *cp;
		}
		cp++;
	}
	if ( *cp ) {
		NoticeMessage( _("putTitle: title too long: %s"), _("Ok"), NULL, title );
	}
	*tp = '\0';


	return title;
}

/**
 * Set the title of the main window. After loading a file or changing a design
 * this function is called to set the filename and the changed mark in the title
 * bar.
 */

void SetWindowTitle( void )
{
	const char *filename;

	if ( changed > 2 || inPlayback ) {
		return;
	}

	filename = GetLayoutFilename();
	sprintf( message, "%s%s%s - %s(%s)",
	         (filename && filename[0])?filename: _("Unnamed Trackplan"),
	         bReadOnly?_(" (R/O)"):"",
	         changed>0?"*":"",
	         sProdName, sVersion );
	wWinSetTitle( mainW, message );
}



/*****************************************************************************
 *
 * LOAD / SAVE TRACKS
 *
 */

static struct wFilSel_t * loadFile_fs = NULL;
static struct wFilSel_t * saveFile_fs = NULL;
static struct wFilSel_t * examplesFile_fs = NULL;

static char * checkPtFileName1;
static char * checkPtFileName2;
static char * checkPtFileNameBackup;
/** Number of the next checkpoint backup, \<layout\>NN.bkp */
static wIndex_t generations_count = 0;
wIndex_t max_generations_count = 10;
/** Checkpoints since the last save (or autosave) */
static wIndex_t autosave_count = 0;
/** The copy AutoSaveCopy() writes for the current layout, NULL before the
 * first one */
static char * autosaveFile = NULL;
static void RemoveAutoSaveFile( const char * savedFile );

/**
 * Compute checkPtFileName1/checkPtFileName2 if not already done. DoCheckPoint()
 * needs both set before it can save/rename a checkpoint; historically only
 * ExistsCheckpoint() computed them, as a side effect of its own unrelated
 * existence check, so any startup path that skipped calling ExistsCheckpoint()
 * (e.g. -T regression-test mode, which has no reason to probe for a resumable
 * checkpoint) left DoCheckPoint() trying to save to a NULL filename the first
 * time a checkpoint was actually due. Idempotent and cheap, so both callers
 * can call it unconditionally rather than relying on call order.
 */
static void EnsureCheckpointFileNames( void )
{
	// MakeFullpath() allocates a new name each time
	free(checkPtFileName1);
	free(checkPtFileName2);
	MakeFullpath(&checkPtFileName1, workingDir, sCheckPointF, NULL);
	MakeFullpath(&checkPtFileName2, workingDir, sCheckPoint1F, NULL);
}

/** Read the layout design.
 *
 * \param[in] pathName filename including directory
 * \param[in] fileName pointer to filename part in pathName
 * \param[in] full
 * \param[in] noSetCurDir if FALSE current directory is changed to file location
 * \param[in] complain  if FALSE error messages are suppressed
 *
 * \return FALSE in case of load error
 */

/** TRUE if the last ReadTrackFile() stopped early: the file ended inside an
 * object, or the user chose Stop after an input error. */
static BOOL_T readTrackFileIncomplete = FALSE;

BOOL_T ReadTrackFile(
        const char * pathName,
        const char * fileName,
        BOOL_T full,
        BOOL_T noSetCurDir,
        BOOL_T complain )
{
	int count;
	coOrd roomSize;
	long scale;
	char * cp;
	int ret = TRUE;

	paramFile = fopen( pathName, "r" );
	if (paramFile == NULL) {
		if ( complain ) {
			NoticeMessage( MSG_OPEN_FAIL, _("Continue"), NULL, sProdName, pathName,
			               strerror(errno) );
		}
		return FALSE;
	}

	ParamSetInReadTracks(TRUE);
	SetCLocale();
	free(checkPtFileNameBackup);
	checkPtFileNameBackup = NULL;
	paramLineNum = 0;
	paramFileName = strdup( fileName );

	InfoMessage("0", "0");
	count = 0;
	int skipLines = 0;
	BOOL_T skip = FALSE;
	while ( paramFile
	        && ( fgets(paramLine, sizeof paramLine, paramFile) ) != NULL ) {
		count++;
		BOOL_T old_skip = skip;
		skip = FALSE;
		if (count%10 == 0) {
			InfoMessage( "%d", count );
			wFlush();
		}
		paramLineNum++;
		if (strlen(paramLine) == (sizeof paramLine) -1 &&
		    paramLine[(sizeof paramLine)-1] != '\n') {
			ret = InputError( _("Line too long"), TRUE );
			if ( !ret ) {
				break;
			}
		}
		Stripcr( paramLine );
		// Old layouts hold their non-ASCII text in cp1252 (wTextToUTF8())
		wTextToUTF8( paramLine, sizeof paramLine );
		if (paramLine[0] == '#' ||
		    paramLine[0] == '\n' ||
		    paramLine[0] == '\0' ) {
			/* comment */
			continue;
		}

		if (ReadTrack( paramLine )) {
			continue;
		} else if (IsEND( END_TRK_FILE ) ) {
			break;
		} else if (strncmp( paramLine, "VERSION ", 8 ) == 0) {
			paramVersion = strtol( paramLine+8, &cp, 10 );
			if (cp)
				while (*cp && isspace((unsigned char)*cp)) { cp++; }
			if ( paramVersion > iParamVersion ) {
				if (cp && *cp) {
					NoticeMessage( MSG_UPGRADE_VERSION1, _("Ok"), NULL, paramVersion, iParamVersion,
					               sProdName, cp );
				} else {
					NoticeMessage( MSG_UPGRADE_VERSION2, _("Ok"), NULL, paramVersion, iParamVersion,
					               sProdName );
				}
				// Not read: the caller must not treat it as loaded, or Save would
				// write the empty layout over the newer file.
				ret = FALSE;
				break;
			}
			if ( paramVersion < iMinParamVersion ) {
				NoticeMessage( MSG_BAD_FILE_VERSION, _("Ok"), NULL, paramVersion,
				               iMinParamVersion, sProdName );
				ret = FALSE;
				break;
			}
		} else if (!full) {
			ret = InputError( _("unknown command"), TRUE );
			if ( !ret ) {
				break;
			}
		} else if (strncmp( paramLine, "TITLE1 ", 7 ) == 0) {
			SetLayoutTitle(paramLine + 7);
		} else if (strncmp( paramLine, "TITLE2 ", 7 ) == 0) {
			SetLayoutSubtitle(paramLine + 7);
		} else if (strncmp( paramLine, "ROOMSIZE", 8 ) == 0) {
			if ( ParseRoomSize( paramLine+8, &roomSize ) ) {
				SetRoomSize( roomSize );
				/*wFloatSetValue( roomSizeXPD.control, PutDim(roomSize.x) );*/
				/*wFloatSetValue( roomSizeYPD.control, PutDim(roomSize.y) );*/
			} else {
				ret = InputError( _("ROOMSIZE: bad value"), TRUE );
				if ( !ret ) {
					break;
				}
			}
		} else if (strncmp( paramLine, "SCALE ", 6 ) == 0) {
			if ( !DoSetScale( paramLine+6 ) ) {
				ret = InputError( _("SCALE: bad value"), TRUE );
				if ( !ret ) {
					break;
				}
			}
		} else if (strncmp( paramLine, "MAPSCALE ", 9 ) == 0) {
			scale = atol( paramLine+9 );
			if (scale > 1) {
				mapD.scale = scale;
			}
		} else if (strncmp( paramLine, "LAYERS ", 7 ) == 0) {
			ReadLayers( paramLine+7 );
		} else if (strncmp( paramLine, "LAYERGROUP ", 11 ) == 0) {
			ReadLayerGroups( paramLine+11 );
		} else if (strncmp( paramLine, "MANAGENOTES ", 12 ) == 0) {
			ReadNoteNames( paramLine+12 );
		} else {
			if (!old_skip) {
				if (InputError(_("Unknown layout file object - skip until next good object?"),
				               TRUE)) {   //OK to carry on
					/* SKIP until next main line we recognize */
					skip = TRUE;
					skipLines++;
					continue;
				} else {
					break;    //Close File
				}
			} else { skip = TRUE; }
			skipLines++;
		}
	}

	ParamSetInReadTracks(FALSE);
	readTrackFileIncomplete = (paramFile == NULL);
	if (paramFile) {
		fclose(paramFile);
		paramFile = NULL;
	}

	/* Layer Groups (SF #222 phase 0, SF #782): a full layout load whose
	 * file predates Layer Groups gets its old per-layer Linked-Layers
	 * data migrated into groups exactly once, here, after every LAYERS/
	 * LAYERGROUP line has already been read. */
	if ( full && paramVersion < 13 ) {
		MigrateLayerLinksToGroups();
	}

	if ( ret ) {
		if (!noSetCurDir) {
			SetCurrentPath( LAYOUTPATHKEY, fileName );
		}
	}

	if (skipLines>0) {
		NoticeMessage( MSG_LAYOUT_LINES_SKIPPED, _("Ok"), NULL, paramFileName,
		               skipLines);
	}

	paramFile = NULL;

	SetUserLocale();
	free(paramFileName);
	paramFileName = NULL;
	InfoMessage( "%d", count );
	return ret;
}

/**
 * Whether a layout file can be written. access(W_OK) isn't enough: on Windows
 * it only looks at the read-only attribute, not at the folder's permissions,
 * so a layout under Program Files looked writable and every AutoSave of it
 * failed with a notice (Development Issues #124). Opening the file for update
 * asks for what a save needs, and changes nothing.
 *
 * \param path IN a layout file that exists
 * \return TRUE if it can be written
 */
static BOOL_T LayoutWritable( const char * path )
{
	FILE * f = fopen( path, "r+" );
	if ( f == NULL ) {
		return FALSE;
	}
	fclose( f );
	return TRUE;
}

/**
 * Load a layout, replacing the one in memory.
 *
 * \param cnt IN number of files, must be 1
 * \param fileName IN the layout file
 * \param data IN not NULL: keep the background settings
 * \param isExample IN TRUE for File > Examples: the layout is read-only, and
 *        its folder is not the last layout folder
 * \return TRUE, unless the file can't be read
 */
static int LoadTracksAs(
        int cnt,
        char **fileName,
        void * data,
        BOOL_T isExample )
{
	char *nameOfFile = NULL;

	char *extOfFile;

	CHECK( fileName != NULL );
	CHECK( cnt == 1 );

	nameOfFile = FindFilename(fileName[0]);

	// Make sure it exists and it is readable
	if (access(fileName[0], R_OK) != 0) {
		NoticeMessage(MSG_OPEN_FAIL, _("Continue"), NULL, _("Track"), nameOfFile,
		              _("Not Found"));
		return FALSE;
	}

	if ( ! isExample ) {
		SetCurrentPath(LAYOUTPATHKEY, fileName[0]);
	}
	bReadOnly = isExample;
	paramVersion = -1;
	wSetCursor( mainD.d, wCursorWait );
	// Cancel the active command while its tracks still exist
	Reset();
	ClearTracks();
	ResetLayers();
	NoteNameResetAll();
	checkPtMark = changed = 0;
	ResetCheckPointCounts();
	if (!data) {
		LayoutBackGroundInit(
		        TRUE);        //Keep values of background -> will be overridden by archive
	}
	UndoSuspend();
	useCurrentLayer = FALSE;

	/*
	 * Support zipped filetype
	 */
	extOfFile = FindFileExtension( nameOfFile);

//	BOOL_T zipped = FALSE;
	BOOL_T loadXTC = TRUE;
	char * full_path = strdup(fileName[0]);

	if (extOfFile && (strcmp(extOfFile, ZIPFILETYPEEXTENSION )==0)) {

		char * zip_input = GetZipDirectoryName(ARCHIVE_READ);

		//If zipped unpack file into temporary input dir (cleared and re-created)

		DeleteDirectory(zip_input);
		SafeCreateDir(zip_input);

		if (UnpackArchiveFor(fileName[0], nameOfFile, zip_input, FALSE)) {

			char * manifest_file;

			MakeFullpath(&manifest_file, zip_input, "manifest.json", NULL);

			char * manifest = 0;
			long length;

			FILE * f = fopen (manifest_file, "rb");

			if (f) {
				fseek(f, 0, SEEK_END);
				length = ftell(f);
				fseek(f, 0, SEEK_SET);
				manifest = malloc(length + 1);
				if (manifest) {
					manifest[ fread(manifest, 1, length, f) ] = '\0';
				}
				fclose(f);
			} else {
				NoticeMessage(MSG_MANIFEST_OPEN_FAIL, _("Continue"), NULL, manifest_file);
			}
			free(manifest_file);

			char * arch_file = NULL;

			//Set filename to point to included .xtc file
			//Use the name inside manifest (this helps if a user renames the zip)
			if (manifest) {
				arch_file = ParseManifest(manifest, zip_input);
				free(manifest);
			}

			free(full_path);
			full_path = NULL;
			// If no manifest value use same name as the archive
			if (arch_file && arch_file[0]) {
				MakeFullpath(&full_path, zip_input, arch_file, NULL);
			} else {
				MakeFullpath(&full_path, zip_input, nameOfFile, NULL);
			}
			// ParseManifest() returns a copy (Development Issues #112)
			free(arch_file);

			nameOfFile = FindFilename(full_path);
			extOfFile = FindFileExtension(full_path);
			// No usable manifest: the layout is named like the archive, with
			// .xtc for .xtce. Drop the last letter: shifting the extension left
			// made it "tce", so the layout was never found (Development Issues #75).
			if (strcmp(extOfFile, ZIPFILETYPEEXTENSION )==0) {
				extOfFile[strlen(extOfFile)-1] = '\0';
			}
			LOG(log_zip, 1, ("Zip-File %s \n", full_path))
		} else {
			loadXTC = FALSE; // when unzipping fails, don't attempt loading the trackplan
		}
//		zipped = TRUE;

		free(zip_input);


	}

	bReadOnly = isExample || !LayoutWritable( fileName[0] );

	char *copyOfFileName = MyStrdup(fileName[0]);

	unsigned long time0 = wGetTimer();
	BOOL_T loaded = loadXTC
	                && ReadTrackFile( full_path, FindFilename( fileName[0]), TRUE, TRUE, TRUE )
	                && !readTrackFileIncomplete;
	if (loaded) {

		//nameOfFile = NULL;
		//extOfFile = NULL;
		// An example's folder is not where the user's layouts are
		if ( !isExample ) {
			SetCurrentPath( LAYOUTPATHKEY, copyOfFileName );
		}
		SetLayoutFullPath( copyOfFileName, isExample );
		RememberLayoutFile( copyOfFileName );
		SetWindowTitle();

		// Examples never go in the Recent Files list
		if ( !isExample ) {
			AddToRecentFiles(nameOfFile, fileName[0]);
		}
		// The work the checkpoint held has been replaced. Not before: after
		// a failed load the checkpoint is the only copy of it.
		CleanupCheckpointFiles();

		ResolveIndex();
		LOG( log_timereadfile, 1, ( "Read time (%s) = %lu mS \n", fileName[0],
		                            wGetTimer()-time0 ) );
		RecomputeElevations(NULL);
		AttachTrains();
		DoChangeNotification( CHANGE_ALL );
		LayerSetCounts();
	} else {
		/* The previous layout is already gone. Don't keep a partial layout
		 * that could be saved over a good file. */
		ClearTracks();
		ResetLayers();
		NoteNameResetAll();
		checkPtMark = changed = 0;
		SetLayoutFullPath( "", FALSE );
		RememberLayoutFile( NULL );
		SetWindowTitle();
		DoChangeNotification( CHANGE_MAIN|CHANGE_MAP );
	}

	MyFree(copyOfFileName);
	free(full_path);
	full_path = NULL;

	UpdateLayerDlg(curLayer);

	UndoResume();
	Reset();
	FormReloadLayoutDialogs();
	wSetCursor( mainD.d, defaultCursor );
	if (!loaded) {
		InfoMessage( _("The layout file could not be loaded") );
	}
	return TRUE;
}

/**
 * The File > Open callback: load a layout of the user's own.
 *
 * \param cnt IN number of files, must be 1
 * \param fileName IN the layout file
 * \param data IN not NULL: keep the background settings
 * \return TRUE, unless the file can't be read
 */
int LoadTracks(
        int cnt,
        char **fileName,
        void * data)
{
	return LoadTracksAs( cnt, fileName, data, FALSE );
}

/**
 * The File > Examples callback: load an example, read-only.
 *
 * \param cnt IN number of files, must be 1
 * \param fileName IN the example
 * \param data IN ignored
 * \return TRUE, unless the file can't be read
 */
static int LoadExample(
        int cnt,
        char **fileName,
        void * data)
{
	return LoadTracksAs( cnt, fileName, data, TRUE );
}

/**
 * Load a layout XTrackCAD reopens itself: at startup, or with Revert.
 *
 * \param path IN the layout file
 * \param keepBackground IN TRUE: keep the background settings
 * \param isExample IN TRUE if it is an example, as it was when last open
 * \return TRUE, unless the file can't be read
 */
EXPORT int LoadLayout( const char * path, BOOL_T keepBackground,
                       BOOL_T isExample )
{
	// The name may be the layout's own, which the load replaces
	char * copy = MyStrdup( path );
	int rc = LoadTracksAs( 1, &copy, keepBackground ? I2VP( 1 ) : NULL,
	                       isExample );
	MyFree( copy );
	return rc;
}

/**
 * Whether the last layout, which startup and Resume reopen, is an example.
 *
 * \return the misc.lastlayoutexample preference SaveState() wrote
 */
EXPORT BOOL_T GetLastLayoutExample( void )
{
	long iExample;
	wPrefGetInteger( "misc", "lastlayoutexample", &iExample, 0 );
	return iExample == 1;
}

void AddToRecentFiles(const char* displayFileName, const char* fullFileName)
{
	if (displayFileName != NULL) {
		// The list frees copyFile; the label is copied into the menu
		char* copyFile = MyStrdup(fullFileName);
		const char* listName = FindFilename(copyFile);
		wMenuListAdd(fileList_ml, 0, listName, copyFile);
		RecentFilesMenuUpdate();

		SaveRecentFileList();
	}
}

void
SaveRecentFileList()
{
	int count = wMenuListGetCount(fileList_ml);		//index is zero based,
	DynString key;
	DynStringMalloc(&key, 0);

	if (count) {
		for (int index = 0; index < count; index++) {
			void* attributes;

			if (wMenuListGet(fileList_ml, index, &attributes)) {
				DynStringPrintf(&key, RECENT_FILE_KEY "%d", count - index -1 );
				wPrefSetString(RECENT_FILE_SECTION, DynStringToCStr(&key), (char*)attributes);
			}
		}
	}
	DynStringFree(&key);
}

/**
 * Load the layout specified by data, from the Recent Files list: never an
 * example. Filename may contain a full path.
 * \param index IN ignored
 * \param label IN if not NULL, keep the background settings
 * \param data IN path and filename
 */

EXPORT void DoFileList(
        int index,
        const char * label,
        void * data )
{
	LoadLayout( (char*)data, label != NULL, FALSE );
}

/**
 * Write the layout to a file. Leaves the layout's name and bReadOnly alone:
 * the caller decides whether the file is now the layout's own.
 *
 * The layout is written to \<file\>.tmp next to the file (next to the file a
 * symbolic link points to), which replaces the file only once it is complete
 * (SaveFileReplace(), Development Issues #125). Until then the file is as it
 * was, so a save that fails loses nothing. A folder that doesn't take the
 * temporary file fails the save before anything is written.
 *
 * \param fileName IN the file
 * \param complain IN FALSE: no message if the file can't be written
 * \param backup IN TRUE to keep the previous version as \<file\>.bak
 * \return TRUE if the file was written
 */
static BOOL_T DoSaveTracks(
        const char * fileName, BOOL_T complain, BOOL_T backup )
{
	FILE * f;
	time_t clock;
	BOOL_T rc = TRUE;
	char * target = SaveFileTarget( fileName );
	char * temp = SaveFileSibling( target, ".tmp" );
	char * backupName = backup ? SaveFileSibling( target, ".bak" ) : NULL;

	f = FOpenWriteRestricted( temp );
	if (f==NULL) {
		if ( complain ) {
			NoticeMessage( MSG_SAVE_TEMP_FAIL, _("Ok"), NULL, fileName,
			               strerror(errno) );
		}
		free( target );
		free( temp );
		free( backupName );
		return FALSE;
	}
	SetCLocale();
	wSetCursor( mainD.d, wCursorWait );
	time(&clock);
	rc &= fprintf(f,"#%s Version: %s, Date: %s\n", sProdName, sVersion,
	              ctime(&clock) )>0;
	rc &= fprintf(f, "VERSION %d %s\n", iParamVersion, PARAMVERSIONVERSION )>0;
	Stripcr( GetLayoutTitle() );
	Stripcr( GetLayoutSubtitle() );
	rc &= fprintf(f, "TITLE1 %s\n", GetLayoutTitle())>0;
	rc &= fprintf(f, "TITLE2 %s\n", GetLayoutSubtitle())>0;
	rc &= fprintf(f, "MAPSCALE %ld\n", (long)mapD.scale )>0;
	rc &= fprintf(f, "ROOMSIZE %0.6f x %0.6f\n", mapD.size.x, mapD.size.y )>0;
	rc &= fprintf(f, "SCALE %s\n", curScaleName )>0;
	if ( SaveTestFault( SAVE_FAULT_WRITE ) ) {
		// LayoutSaveTest(): the disk is full from here on
		rc = FALSE;
		errno = ENOSPC;
	} else {
		rc &= WriteLayers( f );
		rc &= WriteNoteNames( f );
		rc &= WriteMainNote( f );
		rc &= WriteTracks( f, TRUE );
		rc &= fprintf(f, "%s\n", END_TRK_FILE)>0;
	}
	// Writes are buffered, so a full disk may only show up in fclose(), and
	// fprintf() can succeed while an earlier write failed (Development Issues
	// #75). Check both, or a failed save is reported as done.
	int err = rc ? 0 : errno;
	if ( ferror(f) ) {
		rc = FALSE;
		if ( !err ) { err = errno; }
	}
	// On the disk before it replaces the file, or a crash could leave the
	// file empty after all
	if ( rc && SaveFileSync( f ) != 0 ) {
		rc = FALSE;
		err = errno;
	}
	if ( fclose(f) != 0 ) {
		rc = FALSE;
		if ( !err ) { err = errno; }
	}
	if ( !rc ) {
		if ( complain ) {
			NoticeMessage( MSG_WRITE_FAILURE, _("Ok"), NULL,
			               strerror(err ? err : EIO), fileName );
		}
	} else if ( SaveFileReplace( temp, target, backupName ) != 0 ) {
		rc = FALSE;
		if ( complain ) {
			NoticeMessage( MSG_SAVE_REPLACE_FAIL, _("Ok"), NULL,
			               strerror(errno), fileName );
		}
	}
	if ( !rc ) {
		remove( temp );
	}
	free( target );
	free( temp );
	free( backupName );

	if ( rc ) {
		checkPtMark = changed;
	}
	wSetCursor( mainD.d, defaultCursor );
	SetUserLocale();
	return rc;
}

/************************************************
 * Copy Dependency - copy file into another directory
 *
 * \param[in] name
 * \param[in] target_dir
 *
 * \returns TRUE for success
 *
 */
static BOOL_T CopyDependency(char * name, char * target_dir)
{
	char * backname = FindFilename(name);
	BOOL_T copied = TRUE;
	FILE * source = fopen(name, "rb");

	if (source != NULL) {
		char * target_file;
		MakeFullpath(&target_file, target_dir, backname, NULL);
		FILE * target = fopen(target_file, "wb");

		if (target != NULL) {
			char *buffer = MyMalloc(COPYBLOCKSIZE);
			while (!feof(source)) {
				size_t bytes = fread(buffer, 1, COPYBLOCKSIZE, source);
				if (bytes) {
					fwrite(buffer, 1, bytes, target);
				}
			}
			MyFree(buffer);
			LOG(log_zip, 1, ("Zip-Include %s into %s \n", name, target_file))
			fclose(target);
		} else {
			NoticeMessage(MSG_COPY_FAIL, _("Continue"), NULL, name, target_file);
			copied = FALSE;
		}
		free(target_file);
		fclose(source);
	} else {
		NoticeMessage(MSG_COPY_OPEN_FAIL, _("Continue"), NULL, name);
		copied = FALSE;
	}
	return copied;
}


static doSaveCallBack_p doAfterSave;

/**
 * Save the layout to file. This function handles either cases, classic xtc
 * files as well as xtce zip archives.
 *
 * \param	cnt	Number of files, must be 1
 * \param	fileName name of destination file including extension (xtc or xtce)
 * \param	data unused
 *
 * \returns TRUE for success
 */

static int SaveTracks(
        int cnt,
        char** fileName,
        void* data)
{
	BOOL_T success = FALSE;

	CHECK(fileName != NULL);
	CHECK(cnt == 1);

	char* nameOfFile = FindFilename(fileName[0]);

	SetCurrentPath(LAYOUTPATHKEY, fileName[0]);

	//Support Archive zipped files

	char* extOfFile = FindFileExtension(fileName[0]);

	if (extOfFile && (strcmp(extOfFile, ZIPFILETYPEEXTENSION) == 0)) {

		char* ArchiveName;

		//Set filename to point to be the same as the included .xtc file.
		//This is also in the manifest - in case a user renames the archive file.

		char* zip_output = GetZipDirectoryName(ARCHIVE_WRITE);

		DeleteDirectory(zip_output);
		SafeCreateDir(zip_output);

		MakeFullpath(&ArchiveName, zip_output, nameOfFile, NULL);

		nameOfFile = FindFilename(ArchiveName);
		extOfFile = FindFileExtension(ArchiveName);

		if (extOfFile && strcmp(extOfFile, ZIPFILETYPEEXTENSION) == 0) {
			// Get rid of the 'e'
			extOfFile[3] = '\0';
		}

		char* DependencyDir;

		// The included files are placed (for now) into an includes directory -
		// TODO an array of includes with directories by type
		MakeFullpath(&DependencyDir, zip_output, "includes", NULL);

		SafeCreateDir(DependencyDir);

		char* background = GetLayoutBackGroundFullPath();

		// if used, get the background file
		// else ignore this step
		if (background && background[0]) {
			success = CopyDependency(background, DependencyDir);
		} else {
			background = NULL;
			success = TRUE;
		}
		free(DependencyDir);

		if (success) {
			//The details are stored into the manifest - TODO use arrays for files, locations
			SetCLocale();
			char* json_Manifest = CreateManifest(nameOfFile, background, "includes");
			char* manifest_file;

			MakeFullpath(&manifest_file, zip_output, "manifest.json", NULL);

			FILE* fp = fopen(manifest_file, "wb");
			if (fp != NULL) {
				fputs(json_Manifest, fp);
				fclose(fp);
			} else {
				NoticeMessage(MSG_MANIFEST_FAIL, _("Continue"), NULL, manifest_file);
				success = FALSE;
			}
			SetUserLocale();

			free(manifest_file);
			free(json_Manifest);
		}

		success &= DoSaveTracks(ArchiveName, TRUE, FALSE);

		if (success) {
			if (CreateArchive(zip_output, fileName[0], TRUE) != TRUE) {
				NoticeMessage(MSG_ARCHIVE_FAIL, _("Continue"), NULL, fileName[0], zip_output);
				// Not saved: keep the changed flag and the checkpoint
				success = FALSE;
			}
		}

		free(zip_output);
		free(ArchiveName);

	} else {
		success = DoSaveTracks(fileName[0], TRUE, TRUE);
	}

	if (success) {
		nameOfFile = FindFilename(fileName[0]);
		wMenuListAdd(fileList_ml, 0, nameOfFile, MyStrdup(fileName[0]));
		RecentFilesMenuUpdate();
		checkPtMark = changed = 0;
		bReadOnly = FALSE;
		// The next autosave counts its checkpoints from this save
		autosave_count = 0;
		// ... and the copy the last one wrote is obsolete
		RemoveAutoSaveFile( fileName[0] );

		// Saved under a name of the user's choosing: no longer an example
		SetLayoutFullPath( fileName[0], FALSE );
		// What Revert goes back to; another program may change it later
		RememberLayoutFile( fileName[0] );
		// Only now is the checkpoint obsolete. After a failed save it may
		// be the only copy of the work left, as saving empties the old
		// file first; after Cancel nothing was saved at all.
		CleanupCheckpointFiles();
	}

	if (doAfterSave) {
		doAfterSave();
	}
	return success;
}

/**
 * Save information about current files and some settings to preferences file.
 */

EXPORT void SaveState(void)
{
	SaveParamFileList();
	FormUpdatePrefs();

	wPrefSetString( "misc", "lastlayout", GetLayoutFullPath());
	wPrefSetInteger( "misc", "lastlayoutexample", GetLayoutExample() );

	wPrefFlush("");
}
EXPORT void DoSave( void * doAfterSaveVP )
{
	doAfterSave = doAfterSaveVP;
	if ( bReadOnly || *(GetLayoutFilename()) == '\0') {
		if (saveFile_fs == NULL)
			saveFile_fs = wFilSelCreate( mainW, FS_SAVE, 0, _("Save Tracks"),
			                             sSourceFilePattern, SaveTracks, NULL );
		wFilSelect( saveFile_fs, GetCurrentPath(LAYOUTPATHKEY));
	} else {
		char *temp = GetLayoutFullPath();
		SaveTracks( 1, &temp, NULL );
	}
	SetWindowTitle();
	SaveState();
}

EXPORT void DoSaveAs( void * doAfterSaveVP )
{
	doAfterSave = doAfterSaveVP;
	if (saveFile_fs == NULL)
		saveFile_fs = wFilSelCreate( mainW, FS_SAVE, 0, _("Save Tracks As"),
		                             sSaveFilePattern, SaveTracks, NULL );
	wFilSelect( saveFile_fs, GetCurrentPath(LAYOUTPATHKEY));
	SetWindowTitle();
	SaveState();
}

EXPORT void DoLoad( void )
{
	if (loadFile_fs == NULL)
		loadFile_fs = wFilSelCreate( mainW, FS_LOAD, 0, _("Open Tracks"),
		                             sSourceFilePattern, LoadTracks, NULL );
	wFilSelect( loadFile_fs, GetCurrentPath(LAYOUTPATHKEY));
	paste_offset = zero;
	cursor_offset = zero;
	SaveState();
}


EXPORT void DoExamples( void )
{
	if (examplesFile_fs == NULL) {
		examplesFile_fs = wFilSelCreate( mainW, FS_LOAD, 0,
		                                 _("Example Tracks"),
		                                 sSourceFilePattern, LoadExample, NULL );
	}
	sprintf( message, "%s" FILE_SEP_CHAR "examples" FILE_SEP_CHAR, libDir );
	wFilSelect( examplesFile_fs, message );
	SaveState();
}

/**
 * File > Revert: load the layout file again, as it is on disk now
 * (Development Issues #130). Without unsaved changes nothing is lost, so it
 * reloads at once; with them it asks first. If another program has changed
 * the file since XTrkCAD last loaded or saved it, Revert can't go back to
 * the state the user saved: it says so and asks first, unsaved changes or
 * not (dev ML #4813). A layout never saved has no file to go back to.
 *
 * \param unused IN not used (a menu callback)
 */
EXPORT void DoRevert( void * unused )
{
	const char * path = GetLayoutFullPath();

	if ( path[0] == '\0' ) {
		InfoMessage( _("The layout has not been saved yet: nothing to revert to") );
		return;
	}
	if ( access( path, F_OK ) != 0 ) {
		// Loading would fail and leave an empty layout
		NoticeMessage( MSG_REVERT_FILE_GONE, _("Ok"), NULL, path );
		return;
	}
	if ( LayoutFileChangedOnDisk( path ) ) {
		if ( !NoticeMessage( MSG_REVERT_FILE_CHANGED, _("_Load from disk"),
		                     _("_Cancel"), path ) ) {
			return;
		}
	} else if ( changed
	            && !wNoticeWithIcon( NT_WARNING,
	                                 _("Do you want to return to the last saved state?\n\n"
	                                   "Revert will cause all changes done since last save to be lost."),
	                                 _("_Revert"), _("_Cancel") ) ) {
		return;
	}
	/* load the file, an example again as an example; keep the background */
	LoadLayout( path, TRUE, GetLayoutExample() );
}

static char sCheckPointBF[STR_LONG_SIZE];


static void DoCheckPoint( void )
{
	int rc;

	EnsureCheckpointFileNames();

	if (!checkPtFileNameBackup || (changed <= checkPtInterval+1)) {
		const char * name = GetLayoutFilename();
		sprintf( sCheckPointBF, "%s00.bkp",
		         ( name && *name ) ? name : "unnamed" );
		free(checkPtFileNameBackup);
		MakeFullpath(&checkPtFileNameBackup, workingDir, sCheckPointBF, NULL);
	}

	rename( checkPtFileName1, checkPtFileName2 );

	rc = DoSaveTracks( checkPtFileName1, TRUE, FALSE );

	/* could the check point file be written ok? */
	if ( rc ) {
		/* yes, archive/delete the backup copy of the checkpoint file */
		if (checkPtFileNameBackup) {
			char * spot = strrchr(checkPtFileNameBackup,'.');
			if (spot && spot>checkPtFileNameBackup+3) {
				spot[-2]=generations_count/10+'0';
				spot[-1]=generations_count%10+'0';
			}
			generations_count++;
			if (((autosaveChkPoints == 0) && (generations_count > 5)) ||
			    ((autosaveChkPoints > 0) && (generations_count > autosaveChkPoints)) ) {
				generations_count = 0;
			}
			remove( checkPtFileNameBackup);
			rename( checkPtFileName2, checkPtFileNameBackup );
		} else {
			remove(checkPtFileName2);
		}
	} else {
		/* no, rename the backup copy back to the checkpoint file name */
		rename( checkPtFileName2, checkPtFileName1 );
	}

	wShow( mainW );
}

EXPORT wIndex_t checkPtMark = 0;
EXPORT long checkPtInterval = 10;
EXPORT long autosaveChkPoints = 0;

/**
 * Start counting checkpoints and autosaves anew, for a layout that was just
 * loaded or created with File > New: its first autosave comes after
 * autosaveChkPoints checkpoints of its own, and its first checkpoint backup
 * is \<layout\>00.bkp. Call it together with resetting changed and checkPtMark.
 */
EXPORT void ResetCheckPointCounts( void )
{
	autosave_count = 0;
	generations_count = 0;
	// The copy of the previous layout stays: it may be all that's left of it
	free( autosaveFile );
	autosaveFile = NULL;
}

/** Whether two paths name the same file, as far as their text tells. */
static BOOL_T SamePath( const char * path1, const char * path2 )
{
#ifdef WINDOWS
	for ( ; *path1 && *path2; path1++, path2++ ) {
		char c1 = ( *path1 == '/' ) ? '\\' : tolower( ( unsigned char )*path1 );
		char c2 = ( *path2 == '/' ) ? '\\' : tolower( ( unsigned char )*path2 );
		if ( c1 != c2 ) {
			return FALSE;
		}
	}
	return *path1 == *path2;
#else
	return strcmp( path1, path2 ) == 0;
#endif
}

/**
 * The layout was saved: remove the copy AutoSaveCopy() wrote, unless the
 * layout was saved over that very file.
 *
 * \param savedFile IN the file the layout was saved to
 */
static void RemoveAutoSaveFile( const char * savedFile )
{
	if ( autosaveFile && !SamePath( autosaveFile, savedFile ) ) {
		remove( autosaveFile );
	}
	free( autosaveFile );
	autosaveFile = NULL;
}

/**
 * AutoSave a layout that can't be saved under its own name: one without a
 * name, an example, or a file without write access. The layout keeps its
 * name (or none) and stays read-only and changed. The copy is \<stem\>NN.xtc,
 * stem being the layout's file name without extension or "unnamed", with the
 * first free NN from 01, in the first folder that takes it: the last layout
 * folder, the home folder, the working directory. Later autosaves of the
 * layout overwrite the same file; a real save removes it.
 */
static void AutoSaveCopy( void )
{
	const char * dirs[3];
	const char * name = GetLayoutFilename();
	char * stem;
	char * dot;

	if ( autosaveFile && DoSaveTracks( autosaveFile, FALSE, FALSE ) ) {
		InfoMessage( _("File AutoSaved as %s"), autosaveFile );
		return;
	}
	// First autosave, or its folder is gone: find a new place
	free( autosaveFile );
	autosaveFile = NULL;

	stem = MyStrdup( ( name && *name ) ? name : "unnamed" );
	dot = strrchr( stem, '.' );
	if ( dot && dot != stem ) {
		*dot = '\0';
	}
	dirs[0] = GetCurrentPath( LAYOUTPATHKEY );
	dirs[1] = wGetUserHomeDir();
	dirs[2] = workingDir;
	for ( int d = 0; d < 3 && autosaveFile == NULL; d++ ) {
		for ( int n = 1; n < 100; n++ ) {
			char fileName[STR_LONG_SIZE];
			char * path = NULL;
			snprintf( fileName, sizeof fileName, "%s%02d.xtc", stem, n );
			MakeFullpath( &path, dirs[d], fileName, NULL );
			if ( access( path, F_OK ) == 0 ) {
				free( path );
				continue;
			}
			if ( DoSaveTracks( path, FALSE, FALSE ) ) {
				autosaveFile = path;
			} else {
				free( path );
			}
			// A folder that can't take this file won't take the next one
			break;
		}
	}
	MyFree( stem );

	if ( autosaveFile ) {
		InfoMessage( _("File AutoSaved as %s"), autosaveFile );
	} else {
		InfoMessage( _("AutoSave failed: no folder could be written") );
	}
}

/**
 * AutoSave a layout over its own file. If that fails, a notice on every
 * AutoSave would be no help: the save shows none, the layout becomes
 * read-only, so the next Save asks for a new name, and AutoSaveCopy() writes
 * the copy.
 */
static void AutoSaveOwnFile( void )
{
	char * path = MyStrdup( GetLayoutFullPath() );
	BOOL_T saved;

	doAfterSave = NULL;
	NoticesQuiet( TRUE );
	saved = SaveTracks( 1, &path, NULL );
	NoticesQuiet( FALSE );
	if ( saved ) {
		SetWindowTitle();               // as DoSave() does: drop the '*'
		SaveState();
		InfoMessage( _("File AutoSaved") );
	} else {
		bReadOnly = TRUE;
		SetWindowTitle();
		AutoSaveCopy();
		if ( autosaveFile ) {
			InfoMessage( _("%s can't be written: AutoSaved as %s"),
			             FindFilename( path ), autosaveFile );
		}
	}
	MyFree( path );
}

EXPORT void TryCheckPoint()
{
	if (checkPtInterval > 0
	    && changed >= checkPtMark + (wIndex_t) checkPtInterval
	    && !inPlayback) {
		DoCheckPoint();
		checkPtMark = changed;

		autosave_count++;

		if ((autosaveChkPoints>0) && (autosave_count>=autosaveChkPoints)) {
			if ( bReadOnly || *(GetLayoutFilename()) == '\0') {
				AutoSaveCopy();
			} else {
				AutoSaveOwnFile();
			}
			autosave_count = 0;
		}
	}
}


/**
 * Remove all temporary files before exiting. When the program terminates
 * normally through the exit choice, files and directories that were created
 * temporarily are removed: xtrkcad.ckp
 *
 *
 */

EXPORT void CleanupCheckpointFiles( void )
{
	if ( checkPtFileName1 ) {
		if (checkPtFileNameBackup) {
			remove( checkPtFileNameBackup );
			rename( checkPtFileName1, checkPtFileNameBackup );
		}
		remove( checkPtFileName1 );
	}

}

/**
 * Remove all temporary files used for archive handling. When the program terminates
 * normally through the exit choice, files and directories that were created
 * temporarily are removed: zip_in.\<pid\> and zip_out.\<pid\>
 *
 *
 */

EXPORT void CleanupTempArchive(void)
{
	for (int i = ARCHIVE_READ; i <= ARCHIVE_WRITE; ++i) {
		char* tempDir = GetZipDirectoryName(i);
		if (tempDir) {
			DeleteDirectory(tempDir);
			free(tempDir);
		}
	}
}

/**
 * Check for existence of checkpoint file. Existence of a checkpoint file means that XTrkCAD was not properly
 * terminated.
 *
 * \return TRUE if exists, FALSE otherwise
 *
 */

EXPORT int ExistsCheckpoint( void )
{
	struct stat fileStat;

	EnsureCheckpointFileNames();

	if ( !stat( checkPtFileName1, &fileStat ) ) {
		return TRUE;
	} else {
		return FALSE;
	}
}

/**
 * Load checkpoint file
 *
 * \param sameName IN TRUE reuse old filename
 * \return TRUE if exists, FALSE otherwise
 *
 */

EXPORT int LoadCheckpoint( BOOL_T sameName )
{
	char *search;

	paramVersion = -1;
	wSetCursor( mainD.d, wCursorWait );

	MakeFullpath(&search, workingDir, sCheckPointF, NULL);
	UndoSuspend();

	// Whether the layout file is still the one last saved is unknown
	RememberLayoutFile( NULL );
	if (ReadTrackFile( search, search + strlen(search) - strlen( sCheckPointF ),
	                   TRUE, TRUE, TRUE )) {
		ResolveIndex();
		LayoutBackGroundInit(FALSE);    //Get Prior BackGround
		LayoutBackGroundSave();		    //Save Background Values

		if (sameName) {
			BOOL_T isExample = GetLastLayoutExample();
			const char * initialFile = (char*)wPrefGetString("misc", "lastlayout");
			if (initialFile && strlen(initialFile)) {
				// As LoadTracksAs() does: an example stays read-only, and its
				// folder isn't the last layout folder. A file that is gone
				// isn't read-only: Save writes it again.
				if ( !isExample ) {
					SetCurrentPath( LAYOUTPATHKEY, initialFile );
				}
				bReadOnly = isExample
				            || ( access( initialFile, F_OK ) == 0
				                 && !LayoutWritable( initialFile ) );
				SetLayoutFullPath( initialFile, isExample );
			} else { SetLayoutFullPath( "", FALSE ); }
		} else { SetLayoutFullPath( "", FALSE ); }

		RecomputeElevations(NULL);
		AttachTrains();
		DoChangeNotification( CHANGE_ALL );

	} else { SetLayoutFullPath( "", FALSE ); }

	LayerSetCounts();
	UpdateLayerDlg(curLayer);

	Reset();
	UndoResume();

	wSetCursor( mainD.d, defaultCursor );


	SetWindowTitle();
	checkPtMark = changed = 1;
	free( search );
	return TRUE;
}

/*****************************************************************************
 *
 * IMPORT / EXPORT
 *
 */

static struct wFilSel_t * exportFile_fs;
static struct wFilSel_t * importFile_fs;

static int importAsModule;



/*******************************************************************************
 *
 * Import Layout Dialog
 *
 */

static int ImportTracks(
        int cnt,
        char **fileName,
        void * data )
{
	const char *nameOfFile;
	long paramVersionOld = paramVersion;

	CHECK( fileName != NULL );
	CHECK( cnt == 1 );

	nameOfFile = FindFilename(fileName[ 0 ]);
	paramVersion = -1;
	wSetCursor( mainD.d, wCursorWait );
	Reset();
	SetAllTrackSelect( FALSE );
	int saveLayer = curLayer;
	int layer = 0;
	if (importAsModule) {
		layer = FindUnusedLayer(0);
		if (layer==-1) { return FALSE; }
		char LayerName[80];
		LayerName[0] = '\0';
		snprintf(LayerName, sizeof LayerName, _("Module - %s"), nameOfFile);
		if (layer>=0) { SetCurrLayer(layer, NULL, 0, NULL, NULL); }
		SetLayerName(layer,LayerName);
	}
	ImportStart();
	UndoStart( _("Import Tracks"), "importTracks" );
	useCurrentLayer = TRUE;
	ReadTrackFile( fileName[ 0 ], nameOfFile, FALSE, FALSE, TRUE );
	ImportEnd(zero, TRUE, FALSE);
	if (importAsModule) { SetLayerModule(layer,TRUE); }
	useCurrentLayer = FALSE;
	SetCurrLayer(saveLayer, NULL, 0, NULL, NULL);
	/*DoRedraw();*/
	EnableCommands();
	wSetCursor( mainD.d, defaultCursor );
	paramVersion = paramVersionOld;
	DoCommandB( I2VP(selectCmdInx) );
	SelectRecount();
	return TRUE;
}

static void DoImport( const void * type )
{
	if (importFile_fs == NULL)
		importFile_fs = wFilSelCreate( mainW, FS_LOAD, 0,
		                               type == 0 ? _("Import Tracks") : _("Import Module"),
		                               sImportFilePattern, ImportTracks, NULL );

	wFilSelect( importFile_fs, GetCurrentPath(LAYOUTPATHKEY));
}

EXPORT void DoImportObjects( void * unused )
{
	importAsModule = FALSE;
	DoImport( unused );
}

EXPORT void DoImportModule( void * unused )
{
	importAsModule = TRUE;
	DoImport( unused );
}


/**
 * Export the selected track pieces
 *
 * \param cnt IN Count of filenames, should always be 1
 * \param fileName IN array of fileNames with cnt names
 * \param data IN unused
 * \return FALSE on error, TRUE on success
 */

static int DoExportTracks(
        int cnt,
        char **fileName,
        void * data )
{
	FILE * f;
	time_t clock;

	CHECK( fileName != NULL );
	CHECK( cnt == 1 );

	SetCurrentPath( LAYOUTPATHKEY, fileName[ 0 ] );
	f = fopen( fileName[ 0 ], "w" );
	if (f==NULL) {
		NoticeMessage( MSG_OPEN_FAIL, _("Continue"), NULL, _("Export"), fileName[0],
		               strerror(errno) );
		return FALSE;
	}

	SetCLocale();

	wSetCursor( mainD.d, wCursorWait );
	time(&clock);
	fprintf(f,"#%s Version: %s, Date: %s\n", sProdName, sVersion, ctime(&clock) );
	fprintf(f, "VERSION %d %s\n", iParamVersion, PARAMVERSIONVERSION );
	coOrd offset;
	ExportTracks( f, &offset );
	fprintf(f, "%s\n", END_TRK_FILE);
	fclose(f);

	SetUserLocale();

	Reset();
	wSetCursor( mainD.d, defaultCursor );
	UpdateAllElevations();
	return TRUE;
}


EXPORT void DoExport( void * unused )
{
	if (exportFile_fs == NULL)
		exportFile_fs = wFilSelCreate( mainW, FS_SAVE, 0, _("Export Tracks"),
		                               sImportFilePattern, DoExportTracks, NULL );

	wFilSelect( exportFile_fs, GetCurrentPath(LAYOUTPATHKEY));
}


EXPORT wBool_t editStatus = TRUE;

EXPORT void EditCopy( void * unused )
{
	editStatus = FALSE;
	FILE * f;
	time_t clock;

	if (selectedTrackCount <= 0) {
		ErrorMessage( MSG_NO_SELECTED_TRK );
		return;
	}
	f = fopen( clipBoardN, "w" );
	if (f == NULL) {
		NoticeMessage( MSG_OPEN_FAIL, _("Continue"), NULL, _("Clipboard"), clipBoardN,
		               strerror(errno) );
		return;
	}

	SetCLocale();

	time(&clock);
	fprintf(f,"#%s Version: %s, Date: %s\n", sProdName, sVersion, ctime(&clock) );
	fprintf(f, "VERSION %d %s\n", iParamVersion, PARAMVERSIONVERSION );
	ExportTracks(f, &paste_offset );
	fprintf(f, "%s\n", END_TRK_FILE );
	SetUserLocale();
	fclose(f);

	editStatus = TRUE;
}


EXPORT void EditCut( void * unused )
{
	EditCopy(NULL);
	if ( !editStatus ) { return; }
	SelectDelete();
}


/**
 * Paste clipboard content. XTrackCAD uses a disk file as clipboard replacement. This file is read and the
 * content is inserted.
 *
 * \return    TRUE if success, FALSE on error (file not found)
 */

static BOOL_T EditPastePlace( wBool_t inPlace )
{

	BOOL_T rc = TRUE;

	wSetCursor( mainD.d, wCursorWait );
	Reset();
	SetAllTrackSelect( FALSE );

	double offset = 20*mainD.scale/mainD.dpi;

	paste_offset.x += offset;
	paste_offset.y += offset;


	ImportStart();
	UndoStart( _("Paste"), "paste" );
	useCurrentLayer = TRUE;
	if ( !ReadTrackFile( clipBoardN, sClipboardF, FALSE, TRUE, FALSE ) ) {
		NoticeMessage( MSG_CANT_PASTE, _("Continue"), NULL );
		rc = FALSE;
	}
	if (inPlace) {
		ImportEnd(paste_offset, FALSE, TRUE);
	} else {
		ImportEnd(zero, FALSE, FALSE);
	}
	useCurrentLayer = FALSE;
	/*DoRedraw();*/
	EnableCommands();
	wSetCursor( mainD.d, defaultCursor );
	DoCommandB( I2VP(selectCmdInx) );
	SelectRecount();
	UpdateAllElevations();

	return rc;
}

EXPORT void EditPaste( void * unused )
{
	editStatus = EditPastePlace(FALSE);
}

EXPORT void EditClone( void * unused )
{
	EditCopy( NULL );
	if ( !editStatus ) { return; }
	editStatus = EditPastePlace(TRUE);
}

/*****************************************************************************
 *
 * INITIALIZATION
 *
 */


EXPORT void LoadFileList(void)
{
	DynString key;
	const char * cp;
	const char *fileName, *pathName;

	DynStringMalloc(&key, 0);

	for (int inx = 0; inx <NUM_FILELIST; inx++) {

		DynStringPrintf(&key, RECENT_FILE_KEY "%d", inx);
		cp = wPrefGetString(RECENT_FILE_SECTION, DynStringToCStr(&key));
		if (!cp) {
			continue;
		}
		pathName = MyStrdup(cp);
		fileName = FindFilename((char *) pathName);
		if (fileName) {
			wMenuListAdd(fileList_ml, 0, fileName, pathName);
		}
	}

	DynStringFree(&key);
	RecentFilesMenuUpdate();
}



/**
 * Compare two saved layouts, leaving out the first line, which holds the date,
 * and MAPSCALE, which follows from the window size. Reports the first
 * difference.
 *
 * \param path1 IN first layout
 * \param path2 IN second layout
 * \return TRUE if they're the same
 */
static BOOL_T SavedLayoutsMatch( const char * path1, const char * path2 )
{
	static char line1[STR_HUGE_SIZE], line2[STR_HUGE_SIZE];
	FILE * f1 = fopen( path1, "r" );
	FILE * f2 = fopen( path2, "r" );
	BOOL_T match = FALSE;
	if ( f1 && f2 ) {
		long lineNum = 0;
		while ( TRUE ) {
			char * p1 = fgets( line1, sizeof line1, f1 );
			char * p2 = fgets( line2, sizeof line2, f2 );
			lineNum++;
			if ( p1 == NULL || p2 == NULL ) {
				match = ( p1 == p2 );
				if ( !match ) {
					lprintf( "  FAIL: %s and %s: different length at line %ld\n",
					         path1, path2, lineNum );
				}
				break;
			}
			if ( lineNum > 1 && strncmp( line1, "MAPSCALE ", 9 ) != 0
			     && strcmp( line1, line2 ) != 0 ) {
				lprintf( "  FAIL: %s and %s differ at line %ld:\n  %s  %s",
				         path1, path2, lineNum, line1, line2 );
				break;
			}
		}
	} else {
		lprintf( "  FAIL: can't open %s or %s\n", path1, path2 );
	}
	if ( f1 ) {
		fclose( f1 );
	}
	if ( f2 ) {
		fclose( f2 );
	}
	return match;
}

/**
 * Load a layout and return its track count, or -1 if it didn't load.
 */
static int RoundTripLoad( char * path )
{
	int count = 0;
	track_p trk;
	// LoadTracks() would stop at a notice with nobody to answer it
	if ( access( path, R_OK ) != 0 ) {
		lprintf( "  FAIL: %s is missing\n", path );
		return -1;
	}
	if ( !LoadTracks( 1, &path, NULL ) ) {
		lprintf( "  FAIL: can't load %s\n", path );
		return -1;
	}
	TRK_ITERATE( trk ) {
		count++;
	}
	return count;
}

/**
 * Regression test for -T<layout>: load a layout, save it, load the saved copy
 * and save again. The two saves have to match, and every load has to give the
 * same number of tracks. The same goes for the archive format (.xtce), saved
 * both elsewhere and in the working directory, where CreateArchive() builds
 * it. It's a check that nothing gets lost or changed by saving, whichever
 * version of the program wrote the original.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutRoundTripTest( const char * pathName )
{
	char * dir = NULL;
	char * save1 = NULL, * save2 = NULL, * archive = NULL, * save3 = NULL;
	char * archive2 = NULL;
	char * source = MyStrdup( pathName );
	int nFail = 0;
	int count1, count2 = -1, count3 = -1;

	MakeFullpath( &dir, workingDir, "roundtrip", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &save1, dir, "roundtrip1.xtc", NULL );
	MakeFullpath( &save2, dir, "roundtrip2.xtc", NULL );
	MakeFullpath( &archive, dir, "roundtrip.xtce", NULL );
	MakeFullpath( &save3, dir, "roundtrip3.xtc", NULL );
	MakeFullpath( &archive2, workingDir, "roundtrip.xtce", NULL );

	count1 = RoundTripLoad( source );
	// Which file Save would now write to: none, if the load failed
	char * current = GetLayoutFullPath();
	lprintf( "%s: current layout \"%s\"\n", source, current ? current : "" );
	if ( count1 <= 0 ) {
		lprintf( "  FAIL: %s: %d tracks\n", source, count1 );
		nFail = 1;
		goto done;
	}
	lprintf( "%s: %d tracks\n", source, count1 );
	// The second archive save replaces the first, as saving a layout again does
	if ( !SaveTracks( 1, &save1, NULL ) || !SaveTracks( 1, &archive, NULL )
	     || !SaveTracks( 1, &archive, NULL ) || !SaveTracks( 1, &archive2, NULL )
	     || !SaveTracks( 1, &archive2, NULL ) ) {
		lprintf( "  FAIL: can't save\n" );
		nFail = 1;
		goto done;
	}

	count2 = RoundTripLoad( save1 );
	if ( count2 != count1 ) {
		lprintf( "  FAIL: saved layout has %d tracks\n", count2 );
		nFail++;
	}
	if ( !SaveTracks( 1, &save2, NULL ) || !SavedLayoutsMatch( save1, save2 ) ) {
		nFail++;
	}

	count3 = RoundTripLoad( archive );
	if ( count3 != count1 ) {
		lprintf( "  FAIL: saved archive has %d tracks\n", count3 );
		nFail++;
	}
	if ( !SaveTracks( 1, &save3, NULL ) || !SavedLayoutsMatch( save1, save3 ) ) {
		nFail++;
	}

	if ( RoundTripLoad( archive2 ) != count1 ) {
		lprintf( "  FAIL: archive in the working directory is wrong\n" );
		nFail++;
	}

done:
	free( dir );
	free( archive2 );
	free( save1 );
	free( save2 );
	free( archive );
	free( save3 );
	MyFree( source );
	return nFail;
}

/**
 * Clear the layout as File > New does (DoClearAfter(), misc.c), without the
 * dialogs: what a crash leaves before the restart restores a checkpoint.
 */
static void CheckpointTestClear( void )
{
	Reset();
	ClearTracks();
	ResetLayers();
	checkPtMark = changed = 0;
	SetLayoutFullPath( "", FALSE );
}

/**
 * Check the layout after one way of opening or saving it (Development Issues
 * #124): whether it is an example, read-only if so, and stored as such for
 * the next start, and that an example's folder didn't become the last
 * layout folder.
 *
 * \param step IN what was done, for the log
 * \param isExample IN TRUE if the layout has to be an example
 * \param layoutDir IN the last layout folder, which an example leaves
 *        alone, or NULL
 * \return number of failed checks
 */
static int CheckpointTestExample( const char * step, BOOL_T isExample,
                                  const char * layoutDir )
{
	int nFail = 0;
	SaveState();
	if ( GetLayoutExample() != isExample ) {
		lprintf( "  FAIL: %s: the layout is %san example\n", step,
		         isExample ? "not " : "" );
		nFail++;
	}
	if ( GetLastLayoutExample() != isExample ) {
		lprintf( "  FAIL: %s: the next start opens it as %san example\n",
		         step, isExample ? "not " : "" );
		nFail++;
	}
	if ( isExample && !bReadOnly ) {
		lprintf( "  FAIL: %s: the example isn't read-only\n", step );
		nFail++;
	}
	if ( !isExample && bReadOnly ) {
		lprintf( "  FAIL: %s: the layout, which can be written, is"
		         " read-only\n", step );
		nFail++;
	}
	if ( layoutDir && strcmp( GetCurrentPath( LAYOUTPATHKEY ),
	                          layoutDir ) != 0 ) {
		lprintf( "  FAIL: %s: the last layout folder is now %s\n", step,
		         GetCurrentPath( LAYOUTPATHKEY ) );
		nFail++;
	}
	return nFail;
}

/**
 * Count the tracks of the layout in memory.
 */
static int CheckpointTestCount( void )
{
	int count = 0;
	track_p trk;
	TRK_ITERATE( trk ) {
		count++;
	}
	return count;
}

/**
 * Regression test for -Tcheckpoint:&lt;layout&gt;: the checkpoint is the only
 * copy of unsaved work after a crash. Load a layout and save it as the
 * reference, then check that:
 * - TryCheckPoint() writes a checkpoint once checkPtInterval changes have
 *   been made, and not before, and that it matches the reference;
 * - the next checkpoint keeps the previous one as a backup;
 * - LoadCheckpoint(), as the restart after a crash calls it, restores the
 *   layout: under its old name ("Resume") or under none ("Resume with New
 *   Name"), counting as changed either way;
 * - a save that fails, or a Save or Open dialog that is cancelled, leaves
 *   the checkpoint in place, and a save that succeeds removes it;
 * - the autosave counts its checkpoints from the last save, and a cancelled
 *   Save or Save As dialog doesn't move the next checkpoint;
 * - the autosave of a layout without a name, or a read-only one, is a copy
 *   in the first writable of the last layout folder and the home folder,
 *   overwritten by the next autosave and removed by a save; the layout
 *   keeps its name, or none, and stays read-only;
 * - an example stays one after a cancelled Open, at the next start, with
 *   Revert and Resume, its AutoSave is a copy, and its folder never becomes
 *   the last layout folder; Save As, a cancelled File > Examples and
 *   opening its file from Recent Files make it a layout like any other;
 * - the AutoSave of a layout that can't be written, though it looked
 *   writable, shows no notice, writes a copy and makes the layout
 *   read-only.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutCheckpointTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL, * reference = NULL, * restored = NULL;
	char * backup = NULL, * missing = NULL, * missingArchive = NULL;
	char * autosaveDir = NULL, * autosaveCopy = NULL, * autosaveNext = NULL;
	char * layoutDir = NULL;
	char backupName[STR_LONG_SIZE];
	long savedInterval = checkPtInterval;
	long savedAutosave = autosaveChkPoints;
	int nFail = 0;
	int count = RoundTripLoad( source );

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "checkpoint", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &reference, dir, "reference.xtc", NULL );
	MakeFullpath( &restored, dir, "restored.xtc", NULL );
	MakeFullpath( &missing, dir, "missing", "reference.xtc", NULL );
	MakeFullpath( &missingArchive, dir, "missing", "reference.xtce", NULL );
	if ( !SaveTracks( 1, &reference, NULL ) ) {
		lprintf( "  FAIL: can't save %s\n", reference );
		nFail++;
		goto done;
	}
	SaveState();            // "lastlayout", which Resume reopens
	CleanupCheckpointFiles();
	if ( ExistsCheckpoint() ) {
		lprintf( "  FAIL: a checkpoint is left from before the test\n" );
		nFail++;
	}

	checkPtInterval = 10;
	autosaveChkPoints = 0;
	checkPtMark = 0;
	changed = 9;
	TryCheckPoint();
	if ( ExistsCheckpoint() ) {
		lprintf( "  FAIL: checkpoint written after %d of %ld changes\n",
		         changed, checkPtInterval );
		nFail++;
	}
	changed = 10;
	TryCheckPoint();
	if ( !ExistsCheckpoint() ) {
		lprintf( "  FAIL: no checkpoint after %ld changes\n", checkPtInterval );
		nFail++;
		goto done;
	}
	if ( !SavedLayoutsMatch( reference, checkPtFileName1 ) ) {
		lprintf( "  FAIL: the checkpoint isn't the layout\n" );
		nFail++;
	}

	// The second checkpoint keeps the first as <layout>01.bkp
	changed = 20;
	TryCheckPoint();
	sprintf( backupName, "%s01.bkp", GetLayoutFilename() );
	MakeFullpath( &backup, workingDir, backupName, NULL );
	if ( access( backup, F_OK ) != 0 ) {
		lprintf( "  FAIL: no backup %s of the previous checkpoint\n", backup );
		nFail++;
	} else if ( !SavedLayoutsMatch( reference, backup ) ) {
		lprintf( "  FAIL: the backup isn't the previous checkpoint\n" );
		nFail++;
	}

	// The program crashed; the restart offers the checkpoint. Resume with
	// New Name first: the checkpoint has to be there for the steps after it.
	CheckpointTestClear();
	LoadCheckpoint( FALSE );
	if ( CheckpointTestCount() != count ) {
		lprintf( "  FAIL: Resume with New Name restored %d of %d tracks\n",
		         CheckpointTestCount(), count );
		nFail++;
	}
	if ( GetLayoutFullPath()[0] != '\0' ) {
		lprintf( "  FAIL: Resume with New Name kept the name \"%s\"\n",
		         GetLayoutFullPath() );
		nFail++;
	}

	// ... or Resume
	CheckpointTestClear();
	LoadCheckpoint( TRUE );
	if ( CheckpointTestCount() != count ) {
		lprintf( "  FAIL: Resume restored %d of %d tracks\n",
		         CheckpointTestCount(), count );
		nFail++;
	}
	if ( strcmp( GetLayoutFullPath(), reference ) != 0 ) {
		lprintf( "  FAIL: Resume named the layout \"%s\", not %s\n",
		         GetLayoutFullPath(), reference );
		nFail++;
	}
	if ( changed <= 0 ) {
		lprintf( "  FAIL: the restored layout doesn't count as changed\n" );
		nFail++;
	}

	// A save that fails keeps the checkpoint: by then the old file may
	// already be emptied, and the checkpoint is the only copy left
	SetLayoutFullPath( missing, FALSE );
	bReadOnly = FALSE;
	DoSave( NULL );
	if ( !ExistsCheckpoint() ) {
		lprintf( "  FAIL: a failed save removed the checkpoint\n" );
		nFail++;
	}

	// The same for a .xtce archive. Its layout file is written in the
	// working directory and works; only moving the archive into place fails
	// (CreateArchive()). That has to count as a failed save too.
	SetLayoutFullPath( missingArchive, FALSE );
	bReadOnly = FALSE;
	DoSave( NULL );
	if ( !ExistsCheckpoint() ) {
		lprintf( "  FAIL: a failed .xtce save removed the checkpoint\n" );
		nFail++;
	}
	if ( changed <= 0 ) {
		lprintf( "  FAIL: after a failed .xtce save the layout doesn't count"
		         " as changed\n" );
		nFail++;
	}
	if ( SaveTracks( 1, &missingArchive, NULL ) ) {
		lprintf( "  FAIL: saving %s reported success\n", missingArchive );
		nFail++;
	}

	// So does Cancel in the Save dialog of a layout with no name
	SetLayoutFullPath( "", FALSE );
	wFilSelSetPlayback( "" );
	DoSave( NULL );
	if ( !ExistsCheckpoint() ) {
		lprintf( "  FAIL: cancelling Save removed the checkpoint\n" );
		nFail++;
	}

	// ... and Cancel in the Open dialog
	wFilSelSetPlayback( "" );
	DoLoad();
	if ( !ExistsCheckpoint() ) {
		lprintf( "  FAIL: cancelling Open removed the checkpoint\n" );
		nFail++;
	}

	// A save that works makes the checkpoint obsolete, and has to hold
	// what the checkpoint restored
	SetLayoutFullPath( restored, FALSE );
	bReadOnly = FALSE;
	DoSave( NULL );
	if ( ExistsCheckpoint() ) {
		lprintf( "  FAIL: the checkpoint is still there after a save\n" );
		nFail++;
	}
	if ( !SavedLayoutsMatch( reference, restored ) ) {
		lprintf( "  FAIL: the restored layout isn't the layout\n" );
		nFail++;
	}

	// The autosave comes after autosaveChkPoints checkpoints since the last
	// save, whether that was an autosave or not
	autosaveChkPoints = 2;
	remove( restored );
	for ( int i = 0; i < 2 && access( restored, F_OK ) != 0; i++ ) {
		changed += 10;
		TryCheckPoint();
	}
	if ( access( restored, F_OK ) != 0 ) {
		lprintf( "  FAIL: no autosave after %ld checkpoints\n",
		         autosaveChkPoints );
		nFail++;
	}
	changed += 10;                          // just after an autosave
	TryCheckPoint();                        // checkpoint 1 of 2
	SaveTracks( 1, &restored, NULL );       // File > Save
	remove( restored );
	changed = 10;
	TryCheckPoint();                        // 1 of 2 again
	if ( access( restored, F_OK ) == 0 ) {
		lprintf( "  FAIL: autosaved after 1 checkpoint since a save\n" );
		nFail++;
	}
	changed = 20;
	TryCheckPoint();                        // 2 of 2: autosave
	if ( access( restored, F_OK ) != 0 ) {
		lprintf( "  FAIL: no autosave after %ld checkpoints\n",
		         autosaveChkPoints );
		nFail++;
	}
	autosaveChkPoints = 0;

	// A Save or Save As dialog that is cancelled doesn't move the next
	// checkpoint
	checkPtMark = 10;
	changed = 15;
	wFilSelSetPlayback( "" );
	DoSaveAs( NULL );
	if ( checkPtMark != 10 ) {
		lprintf( "  FAIL: cancelling Save As moved the checkpoint mark"
		         " to %d\n", checkPtMark );
		nFail++;
	}
	SetLayoutFullPath( "", FALSE );
	wFilSelSetPlayback( "" );
	DoSave( NULL );
	if ( checkPtMark != 10 ) {
		lprintf( "  FAIL: cancelling Save moved the checkpoint mark"
		         " to %d\n", checkPtMark );
		nFail++;
	}

	// The AutoSave of a layout without a name is a copy, unnamed01.xtc in the
	// last layout folder; the layout stays unnamed, read-only and changed
	MakeFullpath( &autosaveDir, dir, "autosave", NULL );
	SafeCreateDir( autosaveDir );
	MakeFullpath( &autosaveCopy, autosaveDir, "unnamed01.xtc", NULL );
	MakeFullpath( &autosaveNext, autosaveDir, "unnamed02.xtc", NULL );
	remove( autosaveCopy );                 // left from an earlier run
	remove( autosaveNext );
	SetCurrentPath( LAYOUTPATHKEY, autosaveCopy );
	SetLayoutFullPath( "", FALSE );
	ResetCheckPointCounts();                // as File > New does
	bReadOnly = TRUE;
	autosaveChkPoints = 1;
	checkPtMark = 0;
	changed = 10;
	TryCheckPoint();
	if ( access( autosaveCopy, F_OK ) != 0 ) {
		lprintf( "  FAIL: no autosave copy %s\n", autosaveCopy );
		nFail++;
	} else if ( !SavedLayoutsMatch( reference, autosaveCopy ) ) {
		lprintf( "  FAIL: the autosave copy isn't the layout\n" );
		nFail++;
	}
	if ( GetLayoutFullPath()[0] != '\0' ) {
		lprintf( "  FAIL: the autosave named the layout \"%s\"\n",
		         GetLayoutFullPath() );
		nFail++;
	}
	if ( !bReadOnly ) {
		lprintf( "  FAIL: after the autosave the layout isn't read-only\n" );
		nFail++;
	}
	if ( changed <= 0 ) {
		lprintf( "  FAIL: after the autosave the layout doesn't count as"
		         " changed\n" );
		nFail++;
	}
	changed = 20;                           // the next one overwrites it
	TryCheckPoint();
	if ( access( autosaveNext, F_OK ) == 0 ) {
		lprintf( "  FAIL: the second autosave wrote a second file\n" );
		nFail++;
	}
	if ( !bReadOnly ) {
		lprintf( "  FAIL: a checkpoint made the layout writable\n" );
		nFail++;
	}
	// A real save makes the copy obsolete
	SaveTracks( 1, &restored, NULL );
	if ( access( autosaveCopy, F_OK ) == 0 ) {
		lprintf( "  FAIL: the autosave copy is still there after a save\n" );
		nFail++;
	}
	if ( bReadOnly ) {
		lprintf( "  FAIL: after a save the layout is still read-only\n" );
		nFail++;
	}

	// A read-only layout in a folder that is gone: the copy is named after
	// the layout and goes to the home folder
	SetLayoutFullPath( missing, FALSE );
	SetCurrentPath( LAYOUTPATHKEY, missing );
	ResetCheckPointCounts();                // as a load does
	bReadOnly = TRUE;
	checkPtMark = 0;
	changed = 10;
	TryCheckPoint();
	if ( autosaveFile == NULL ) {
		lprintf( "  FAIL: no autosave copy of a layout in a missing folder\n" );
		nFail++;
	} else {
		const char * home = wGetUserHomeDir();
		const char * copyName = FindFilename( autosaveFile );
		if ( strncmp( autosaveFile, home, strlen( home ) ) != 0
		     || strncmp( copyName, "reference", 9 ) != 0
		     || access( autosaveFile, F_OK ) != 0 ) {
			lprintf( "  FAIL: autosave copy %s, not referenceNN.xtc in %s\n",
			         autosaveFile, home );
			nFail++;
		}
		remove( autosaveFile );
	}
	if ( strcmp( GetLayoutFullPath(), missing ) != 0 ) {
		lprintf( "  FAIL: the autosave renamed the layout to \"%s\"\n",
		         GetLayoutFullPath() );
		nFail++;
	}

	// An example stays an example however XTrackCAD reopens it, and stops
	// being one when it is saved under a name of the user's choosing
	// (Development Issues #124). Loading it leaves the last layout folder
	// alone, so its AutoSave copy doesn't go to the examples folder.
	autosaveChkPoints = 0;
	SetCurrentPath( LAYOUTPATHKEY, autosaveCopy );
	layoutDir = MyStrdup( GetCurrentPath( LAYOUTPATHKEY ) );
	wFilSelSetPlayback( reference );
	DoExamples();
	nFail += CheckpointTestExample( "File > Examples", TRUE, layoutDir );
	wFilSelSetPlayback( "" );
	DoLoad();
	nFail += CheckpointTestExample( "cancelled Open", TRUE, layoutDir );
	LoadLayout( wPrefGetString( "misc", "lastlayout" ), TRUE,
	            GetLastLayoutExample() );       // the next start, as wMain()
	nFail += CheckpointTestExample( "the next start", TRUE, layoutDir );
	LoadLayout( GetLayoutFullPath(), TRUE, GetLayoutExample() );    // Revert
	nFail += CheckpointTestExample( "Revert", TRUE, layoutDir );
	checkPtMark = 0;                        // a crash, then Resume
	changed = checkPtInterval;
	TryCheckPoint();
	CheckpointTestClear();
	LoadCheckpoint( TRUE );
	nFail += CheckpointTestExample( "Resume", TRUE, layoutDir );
	if ( strcmp( GetLayoutFullPath(), reference ) != 0 ) {
		lprintf( "  FAIL: Resume named the example \"%s\", not %s\n",
		         GetLayoutFullPath(), reference );
		nFail++;
	}
	// The AutoSave of the reopened example is a copy in the last layout
	// folder, not the example itself
	autosaveChkPoints = 1;
	changed = 2 * checkPtInterval;
	TryCheckPoint();
	if ( autosaveFile == NULL
	     || strncmp( autosaveFile, layoutDir, strlen( layoutDir ) ) != 0 ) {
		lprintf( "  FAIL: the resumed example's AutoSave copy is %s, not in"
		         " %s\n", autosaveFile ? autosaveFile : "missing", layoutDir );
		nFail++;
	}
	if ( autosaveFile ) {
		remove( autosaveFile );
	}
	autosaveChkPoints = 0;
	SaveTracks( 1, &restored, NULL );       // Save As
	nFail += CheckpointTestExample( "Save As", FALSE, NULL );
	wFilSelSetPlayback( "" );
	DoExamples();
	nFail += CheckpointTestExample( "cancelled Examples", FALSE, NULL );
	LoadLayout( wPrefGetString( "misc", "lastlayout" ), TRUE,
	            GetLastLayoutExample() );
	nFail += CheckpointTestExample( "the next start after Save As", FALSE,
	                                NULL );
	// Opened as a file, from Recent Files or File > Open, an example is a
	// layout like any other
	DoFileList( 0, NULL, reference );
	nFail += CheckpointTestExample( "Recent Files", FALSE, NULL );
	MyFree( layoutDir );

	// A layout that looked writable but can't be written (on Windows, one
	// under Program Files): its AutoSave holds back the notice, writes a
	// copy and makes the layout read-only, so Save asks for a new name
	SetLayoutFullPath( missing, FALSE );
	bReadOnly = FALSE;
	ResetCheckPointCounts();
	autosaveChkPoints = 1;
	checkPtMark = 0;
	changed = checkPtInterval;
	TryCheckPoint();
	if ( autosaveFile == NULL || access( autosaveFile, F_OK ) != 0 ) {
		lprintf( "  FAIL: no AutoSave copy of a layout that can't be"
		         " written\n" );
		nFail++;
	}
	if ( !bReadOnly ) {
		lprintf( "  FAIL: after its AutoSave failed the layout isn't"
		         " read-only\n" );
		nFail++;
	}
	if ( strcmp( GetLayoutFullPath(), missing ) != 0 ) {
		lprintf( "  FAIL: the failed AutoSave renamed the layout to \"%s\"\n",
		         GetLayoutFullPath() );
		nFail++;
	}
	if ( autosaveFile ) {
		remove( autosaveFile );
	}
	autosaveChkPoints = 0;

	ResetCheckPointCounts();
	autosaveChkPoints = 0;
	bReadOnly = FALSE;

done:
	checkPtInterval = savedInterval;
	autosaveChkPoints = savedAutosave;
	free( dir );
	free( reference );
	free( restored );
	free( backup );
	free( missing );
	free( missingArchive );
	free( autosaveDir );
	free( autosaveCopy );
	free( autosaveNext );
	MyFree( source );
	return nFail;
}

/** Whether the files at \a path1 and \a path2 hold the same bytes. */
static BOOL_T BackgroundTestSameFile( const char * path1, const char * path2 )
{
	FILE * f1 = fopen( path1, "rb" );
	FILE * f2 = fopen( path2, "rb" );
	BOOL_T same = ( f1 != NULL && f2 != NULL );
	while ( same ) {
		int c1 = getc( f1 );
		int c2 = getc( f2 );
		if ( c1 != c2 ) {
			same = FALSE;
		} else if ( c1 == EOF ) {
			break;
		}
	}
	if ( f1 ) {
		fclose( f1 );
	}
	if ( f2 ) {
		fclose( f2 );
	}
	return same;
}

/** A 4 x 4 red PNG, the background image of the background test */
static const unsigned char backgroundTestPng[] = {
	0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
	0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04,
	0x08, 0x02, 0x00, 0x00, 0x00, 0x26, 0x93, 0x09, 0x29, 0x00, 0x00, 0x00,
	0x10, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
	0x47, 0x0C, 0xC4, 0x71, 0x00, 0xAE, 0x93, 0x0F, 0xF1, 0xD0, 0x5F, 0x23,
	0x9E, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60,
	0x82
};

/**
 * Regression tests for -Tbackground:&lt;layout&gt; and
 * -Tbackgroundutf8:&lt;layout&gt;: a background image goes into a .xtce
 * archive and comes back from it. Load the layout, give it an image as
 * background as the Layout dialog does (LoadImageFile()), save it as .xtce,
 * which copies the image into the archive (CopyDependency()) and names it in
 * the manifest, clear the background, and load the archive again. The layout
 * has to come back with a background, named as the image and holding the same
 * bytes. The test writes the image itself, a 4 x 4 PNG in the working
 * directory, so no file it reads is named on the command line.
 *
 * The utf8 variant names the archive and the image with letters outside
 * ASCII, some outside cp1252 too. libzip takes file names as UTF-8 on every
 * platform, so on Windows the names, held in the system code page, have to be
 * converted where they go into the archive and the manifest (archive.c,
 * manifest.c). It also checks the archive holds the image under its UTF-8
 * name, and that every name in it is UTF-8 (ArchiveHasUTF8Entry()).
 *
 * \param pathName IN the layout
 * \param archiveName IN the archive's file name, UTF-8
 * \param imageName IN the image's file name, UTF-8
 * \param checkEntries IN check the names stored in the archive
 * \return number of failed checks
 */
static int BackgroundTestNamed( const char * pathName, const char * archiveName,
                                const char * imageName, BOOL_T checkEntries )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL, * archive = NULL, * image = NULL;
	int nFail = 0;
	int count;

	count = RoundTripLoad( source );
	if ( count <= 0 ) {
		lprintf( "  FAIL: background: %s didn't load\n", source );
		MyFree( source );
		return 1;
	}
	MakeFullpath( &dir, workingDir, "background", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &archive, dir, archiveName, NULL );
	MakeFullpath( &image, dir, imageName, NULL );
#ifdef UTFCONVERT
	// File names are in the system code page on Windows (common.h)
	ConvertUTF8ToSystem( archive );
	ConvertUTF8ToSystem( image );
#endif
	// Binary: in text mode Windows writes the PNG's 0x0A bytes as 0x0D 0x0A
	FILE * f = FOpenWriteRestrictedBinary( image );
	if ( f == NULL
	     || fwrite( backgroundTestPng, sizeof backgroundTestPng, 1, f ) != 1 ) {
		lprintf( "  FAIL: background: can't write %s\n", image );
		if ( f ) {
			fclose( f );
		}
		nFail++;
		goto done;
	}
	fclose( f );
	lprintf( "%s: %d tracks, background %s\n", source, count, image );

	LoadImageFile( 1, &image, NULL );
	if ( !HasBackGround() ) {
		lprintf( "  FAIL: background: %s wasn't taken as background\n", image );
		nFail++;
		goto done;
	}
	if ( !SaveTracks( 1, &archive, NULL ) ) {
		lprintf( "  FAIL: background: can't save %s\n", archive );
		nFail++;
		goto done;
	}
	// A layout loaded from another file doesn't keep the background
	LayoutBackGroundInit( TRUE );
	if ( HasBackGround() ) {
		lprintf( "  FAIL: background: still there after it was cleared\n" );
		nFail++;
	}

	if ( RoundTripLoad( archive ) != count ) {
		lprintf( "  FAIL: background: the archive doesn't hold %d tracks\n", count );
		nFail++;
	}
	char * loaded = GetLayoutBackGroundFullPath();
	if ( !HasBackGround() || loaded == NULL || loaded[0] == '\0' ) {
		lprintf( "  FAIL: background: the archive brought no background back\n" );
		nFail++;
	} else if ( strcmp( FindFilename( loaded ), FindFilename( image ) ) != 0 ) {
		lprintf( "  FAIL: background: came back as %s, not %s\n",
		         FindFilename( loaded ), FindFilename( image ) );
		nFail++;
	} else if ( !BackgroundTestSameFile( loaded, image ) ) {
		lprintf( "  FAIL: background: %s isn't a copy of %s\n", loaded, image );
		nFail++;
	}
	if ( checkEntries ) {
		char * entry = NULL;
		MakeFullpath( &entry, "includes", imageName, NULL );
		for ( char * c = entry; *c; c++ ) {
			if ( *c == '\\' ) {
				*c = '/';       // Names in a zip archive use '/'
			}
		}
		if ( !ArchiveHasUTF8Entry( archive, entry ) ) {
			lprintf( "  FAIL: background: %s doesn't hold %s by its UTF-8 name,"
			         " or has a name that isn't UTF-8\n", archive, entry );
			nFail++;
		}
		free( entry );
	}
	lprintf( "background: %s: %d failed checks\n", source, nFail );

done:
	free( dir );
	free( archive );
	free( image );
	MyFree( source );
	return nFail;
}

/**
 * -Tbackground:&lt;layout&gt;, see BackgroundTestNamed()
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutBackgroundTest( const char * pathName )
{
	return BackgroundTestNamed( pathName, "background.xtce",
	                            "background-test.png", FALSE );
}

/**
 * -Tbackgroundutf8:&lt;layout&gt;, see BackgroundTestNamed(). The archive is
 * named Mueller-Strasse with u-umlaut and sharp s (in cp1252), the image Lodz
 * with Polish letters (not in cp1252). The names are written as UTF-8 bytes,
 * so this file stays ASCII.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutBackgroundUTF8Test( const char * pathName )
{
	return BackgroundTestNamed( pathName,
	                            "M\xC3\xBCller-Stra\xC3\x9F" "e.xtce",
	                            "\xC5\x81\xC3\xB3" "d\xC5\xBA.png", TRUE );
}

/**
 * Save the layout in memory to \a path under the title \a title, so each
 * saved version can be told from the others, and keep a copy of the result
 * as \a copy.
 *
 * \param path IN the file to save to
 * \param title IN the layout title to save with
 * \param copy IN where to copy the saved file, or NULL
 * \return TRUE if the save reported success
 */
static BOOL_T SaveTestSave( char * path, const char * title,
                            const char * copy )
{
	BOOL_T saved;
	SetLayoutTitle( title );
	saved = SaveTracks( 1, &path, NULL );
	if ( saved && copy ) {
		remove( copy );
		Copyfile( path, copy );
	}
	return saved;
}

/**
 * Check that \a path holds the same bytes as \a expected.
 *
 * \param path IN the file to check
 * \param expected IN the copy of the version it has to hold
 * \param what IN what is checked, for the log
 * \return number of failed checks
 */
static int SaveTestSame( const char * path, const char * expected,
                         const char * what )
{
	if ( access( path, F_OK ) != 0 ) {
		lprintf( "  FAIL: %s: %s is gone\n", what, path );
		return 1;
	}
	if ( !BackgroundTestSameFile( path, expected ) ) {
		lprintf( "  FAIL: %s: %s isn't %s\n", what, path, expected );
		return 1;
	}
	return 0;
}

/**
 * Check that no file \a path is left behind.
 *
 * \param path IN the file that mustn't exist
 * \param what IN what was done, for the log
 * \return number of failed checks
 */
static int SaveTestGone( const char * path, const char * what )
{
	if ( access( path, F_OK ) == 0 ) {
		lprintf( "  FAIL: %s: %s is left behind\n", what, path );
		return 1;
	}
	return 0;
}

/**
 * Regression test for -Tsave:&lt;layout&gt; (Development Issues #125): saving
 * replaces the layout file in one step, so a save that fails leaves the
 * file as it was. Load a layout and check, for a .xtc file and a .xtce
 * archive alike, that:
 * - the first save of a new file leaves no backup;
 * - each save keeps the version before it as \<file\>.bak, and only that one;
 * - a save that fails (a disk that fills up halfway through the file, an
 *   archive that can't be moved into place) reports failure, leaves the
 *   file and its backup as they were and leaves no temporary file next to
 *   it or in the working directory;
 * - (not on Windows) a save keeps the file's permissions, saving to a
 *   symbolic link replaces the file it points to and keeps the link, and
 *   (not as root) a save in a folder that takes no new file fails before
 *   the file is touched.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutSaveTest( const char * pathName )
{
	static const char * const exts[] = { "xtc", "xtce" };
	char * source = MyStrdup( pathName );
	char * dir = NULL;
	char * savedTitle = MyStrdup( GetLayoutTitle() );
	int nFail = 0;
	int count = RoundTripLoad( source );

	if ( count <= 0 ) {
		MyFree( savedTitle );
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "savetest", NULL );
	SafeCreateDir( dir );

	for ( int e = 0; e < 2; e++ ) {
		char name[STR_SHORT_SIZE];
		char * layout = NULL, * backup = NULL, * temp = NULL;
		char * workTemp = NULL, * v1 = NULL, * v2 = NULL, * v3 = NULL;
		BOOL_T archive = ( e == 1 );
		enum saveTestFault_e fault = archive ? SAVE_FAULT_MOVE :
		                             SAVE_FAULT_WRITE;

		snprintf( name, sizeof name, "layout.%s", exts[e] );
		MakeFullpath( &layout, dir, name, NULL );
		snprintf( name, sizeof name, "layout.%s.bak", exts[e] );
		MakeFullpath( &backup, dir, name, NULL );
		snprintf( name, sizeof name, "layout.%s.tmp", exts[e] );
		MakeFullpath( &temp, dir, name, NULL );
		MakeFullpath( &workTemp, workingDir, name, NULL );
		snprintf( name, sizeof name, "v1.%s", exts[e] );
		MakeFullpath( &v1, dir, name, NULL );
		snprintf( name, sizeof name, "v2.%s", exts[e] );
		MakeFullpath( &v2, dir, name, NULL );
		snprintf( name, sizeof name, "v3.%s", exts[e] );
		MakeFullpath( &v3, dir, name, NULL );
		remove( layout );               // left from an earlier run
		remove( backup );
		remove( temp );
		remove( workTemp );

		// The first save of a new file: nothing to back up
		if ( !SaveTestSave( layout, "save test 1", v1 ) ) {
			lprintf( "  FAIL: can't save %s\n", layout );
			nFail++;
			goto nextExt;
		}
		nFail += SaveTestGone( backup, "first save" );
		nFail += SaveTestGone( temp, "first save" );

		// The second keeps the first as the backup
		if ( !SaveTestSave( layout, "save test 2", v2 ) ) {
			lprintf( "  FAIL: can't save %s again\n", layout );
			nFail++;
			goto nextExt;
		}
		nFail += SaveTestSame( backup, v1, "second save, backup" );
		nFail += SaveTestGone( temp, "second save" );

		// A save that fails leaves the file and its backup alone
		saveTestFault = fault;
		if ( SaveTestSave( layout, "save test 3", NULL ) ) {
			lprintf( "  FAIL: %s: the failed save reported success\n", layout );
			nFail++;
		}
		saveTestFault = SAVE_FAULT_NONE;
		nFail += SaveTestSame( layout, v2, "failed save, layout" );
		nFail += SaveTestSame( backup, v1, "failed save, backup" );
		nFail += SaveTestGone( temp, "failed save" );
		nFail += SaveTestGone( workTemp, "failed save" );

		// The next save that works: the backup is the version before it,
		// not the one before that
		if ( !SaveTestSave( layout, "save test 4", v3 ) ) {
			lprintf( "  FAIL: can't save %s after a failed save\n", layout );
			nFail++;
			goto nextExt;
		}
		nFail += SaveTestSame( backup, v2, "save after a failed one, backup" );
		nFail += SaveTestSame( layout, v3, "save after a failed one, layout" );
		nFail += SaveTestGone( temp, "save after a failed one" );

#ifndef WINDOWS
		{
			// The file keeps its permissions
			struct stat st;
			char * link = NULL;
			chmod( layout, 0640 );
			SaveTestSave( layout, "save test 5", NULL );
			if ( stat( layout, &st ) != 0 || ( st.st_mode & 0777 ) != 0640 ) {
				lprintf( "  FAIL: %s: the save changed its permissions from"
				         " 0640 to 0%o\n", layout, ( unsigned )( st.st_mode & 0777 ) );
				nFail++;
			}
			chmod( layout, 0600 );

			// Saving to a symbolic link replaces the file it points to
			snprintf( name, sizeof name, "link.%s", exts[e] );
			MakeFullpath( &link, dir, name, NULL );
			remove( link );
			if ( symlink( FindFilename( layout ), link ) != 0 ) {
				lprintf( "  FAIL: can't create the link %s\n", link );
				nFail++;
			} else {
				Copyfile( layout, v1 );         // the version before
				if ( !SaveTestSave( link, "save test 6", v2 ) ) {
					lprintf( "  FAIL: can't save %s\n", link );
					nFail++;
				} else if ( lstat( link, &st ) != 0 || !S_ISLNK( st.st_mode ) ) {
					lprintf( "  FAIL: saving %s replaced the link\n", link );
					nFail++;
				} else {
					nFail += SaveTestSame( layout, v2, "save to a link, file" );
					nFail += SaveTestSame( backup, v1, "save to a link, backup" );
				}
				remove( link );
			}
			free( link );

			// A folder that takes no new file, with a file that could be
			// written: the save fails before the file is touched. Root
			// writes anyway, so not as root.
			if ( geteuid() != 0 ) {
				Copyfile( layout, v1 );
				chmod( dir, 0555 );
				if ( SaveTestSave( layout, "save test 7", NULL ) ) {
					lprintf( "  FAIL: %s: the save in a folder without write"
					         " access reported success\n", layout );
					nFail++;
				}
				chmod( dir, 0755 );
				nFail += SaveTestSame( layout, v1, "folder without write access" );
				nFail += SaveTestGone( temp, "folder without write access" );
			}
		}
#endif

nextExt:
		saveTestFault = SAVE_FAULT_NONE;
		free( layout );
		free( backup );
		free( temp );
		free( workTemp );
		free( v1 );
		free( v2 );
		free( v3 );
	}

	SetLayoutTitle( savedTitle );
	MyFree( savedTitle );
	free( dir );
	MyFree( source );
	return nFail;
}

/**
 * Check that the layout in memory has the title \a expected.
 *
 * \param expected IN the title of the version that has to be loaded
 * \param what IN what was done, for the log
 * \return number of failed checks
 */
static int RevertTestTitle( const char * expected, const char * what )
{
	if ( strcmp( GetLayoutTitle(), expected ) != 0 ) {
		lprintf( "  FAIL: %s: the layout is '%s', not '%s'\n", what,
		         GetLayoutTitle(), expected );
		return 1;
	}
	return 0;
}

/**
 * Regression test for -Trevert:&lt;layout&gt; (Development Issues #130,
 * dev ML #4813): File > Revert (DoRevert()) goes back to the layout file as
 * it is on disk:
 * - with no unsaved changes and the file as XTrkCAD saved it, it reloads at
 *   once;
 * - with unsaved changes it asks first: Revert reloads, Cancel keeps them;
 * - if another program changed the file since the last save, it warns, with
 *   or without unsaved changes: Load from disk loads the file, Cancel keeps
 *   the layout;
 * - a file that is gone loads nothing, and the layout stays;
 * - a layout that was never saved has no file: Revert loads nothing.
 * Each version of the file is told apart by its layout title; a title set
 * in memory stands for changes that weren't saved.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutRevertTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL, * layout = NULL, * other = NULL, * copyA = NULL;
	char * savedTitle = MyStrdup( GetLayoutTitle() );
	int nFail = 0;
	int count = RoundTripLoad( source );
	track_p trk;

	if ( count <= 0 ) {
		MyFree( savedTitle );
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "reverttest", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &layout, dir, "layout.xtc", NULL );
	MakeFullpath( &other, dir, "other.xtc", NULL );
	MakeFullpath( &copyA, dir, "a.xtc", NULL );

	// Version B, then version A as the open layout
	if ( !SaveTestSave( other, "revert test B", NULL )
	     || !SaveTestSave( layout, "revert test A", copyA ) ) {
		lprintf( "  FAIL: can't save the versions in %s\n", dir );
		nFail++;
		goto done;
	}
	nFail += RevertTestTitle( "revert test A", "saved" );
	if ( LayoutFileChangedOnDisk( layout ) ) {
		lprintf( "  FAIL: the file just saved counts as changed on disk\n" );
		nFail++;
	}

	// The file as saved, nothing unsaved: reloads without asking (Cancel
	// would keep the title set in memory)
	SetLayoutTitle( "revert test memory" );
	SetTestNoticeAnswer( 0 );
	DoRevert( NULL );
	SetTestNoticeAnswer( 1 );
	nFail += RevertTestTitle( "revert test A", "Revert, file as saved" );

	// Unsaved changes, file as saved: the question, Cancel keeps them ...
	SetLayoutTitle( "revert test memory" );
	SetFileChanged();
	SetTestNoticeAnswer( 0 );
	DoRevert( NULL );
	SetTestNoticeAnswer( 1 );
	nFail += RevertTestTitle( "revert test memory", "Revert cancelled" );
	if ( !GetLayoutChanged() ) {
		lprintf( "  FAIL: Revert cancelled: the unsaved changes are gone\n" );
		nFail++;
	}
	// ... Revert reloads
	DoRevert( NULL );
	nFail += RevertTestTitle( "revert test A", "Revert, unsaved changes" );
	if ( GetLayoutChanged() ) {
		lprintf( "  FAIL: Revert: the layout still has unsaved changes\n" );
		nFail++;
	}

	// Another program changes the file; nothing is unsaved here
	Copyfile( other, layout );
	if ( !LayoutFileChangedOnDisk( layout ) ) {
		lprintf( "  FAIL: a file changed on disk isn't noticed\n" );
		nFail++;
	}
	// The warning, Cancel keeps the layout ...
	SetTestNoticeAnswer( 0 );
	DoRevert( NULL );
	SetTestNoticeAnswer( 1 );
	nFail += RevertTestTitle( "revert test A",
	                          "Revert cancelled, file changed on disk" );
	// ... Load from disk loads the file as it is now
	DoRevert( NULL );
	nFail += RevertTestTitle( "revert test B",
	                          "Revert, file changed on disk" );
	if ( LayoutFileChangedOnDisk( layout ) ) {
		lprintf( "  FAIL: the file just loaded counts as changed on disk\n" );
		nFail++;
	}

	// Changed on disk with unsaved changes: the warning, Cancel keeps them ...
	Copyfile( copyA, layout );
	SetLayoutTitle( "revert test memory" );
	SetFileChanged();
	SetTestNoticeAnswer( 0 );
	DoRevert( NULL );
	SetTestNoticeAnswer( 1 );
	nFail += RevertTestTitle( "revert test memory",
	                          "Revert cancelled, changes and file changed" );
	if ( !GetLayoutChanged() ) {
		lprintf( "  FAIL: Revert cancelled: the unsaved changes are gone\n" );
		nFail++;
	}
	// ... Load from disk loads it
	DoRevert( NULL );
	nFail += RevertTestTitle( "revert test A",
	                          "Revert, changes and file changed" );
	if ( GetLayoutChanged() ) {
		lprintf( "  FAIL: Revert: the layout still has unsaved changes\n" );
		nFail++;
	}

	// The file is gone: nothing is loaded, the layout stays
	remove( layout );
	SetLayoutTitle( "revert test memory" );
	DoRevert( NULL );
	nFail += RevertTestTitle( "revert test memory", "Revert, file gone" );
	count = 0;
	TRK_ITERATE( trk ) {
		count++;
	}
	if ( count == 0 || strcmp( GetLayoutFullPath(), layout ) != 0 ) {
		lprintf( "  FAIL: Revert of a file that is gone left %d tracks, "
		         "file '%s'\n", count, GetLayoutFullPath() );
		nFail++;
	}

	// A layout that was never saved: nothing to go back to
	CheckpointTestClear();
	DoRevert( NULL );
	count = 0;
	TRK_ITERATE( trk ) {
		count++;
	}
	if ( count != 0 || GetLayoutFullPath()[0] != '\0' ) {
		lprintf( "  FAIL: Revert of a new layout loaded %d tracks from '%s'\n",
		         count, GetLayoutFullPath() );
		nFail++;
	}

done:
	SetLayoutTitle( savedTitle );
	MyFree( savedTitle );
	free( copyA );
	free( other );
	free( layout );
	free( dir );
	MyFree( source );
	return nFail;
}


/**
 * Save the layout in memory to path and compare it with reference.
 */
static BOOL_T ClipboardTestMatches( char * path, const char * reference,
                                    const char * step )
{
	if ( !SaveTracks( 1, &path, NULL ) || !SavedLayoutsMatch( reference, path ) ) {
		lprintf( "  FAIL: after %s the layout isn't the original\n", step );
		return FALSE;
	}
	return TRUE;
}

/**
 * Select every object but the cars, which the clipboard leaves out.
 */
static void ClipboardTestSelectAll( void )
{
	track_p trk;
	SetAllTrackSelect( TRUE );
	TRK_ITERATE( trk ) {
		if ( QueryTrack( trk, Q_ISTRAIN ) ) {
			ClrTrkBits( trk, TB_SELECTED );
		}
	}
	SelectRecount();
}

/**
 * Count the endpoints of the tracks from first on that are connected to
 * another track, and those connected to a track before first.
 */
static void ClipboardTestConnections( track_p first, int * connected,
                                      int * outside )
{
	*connected = *outside = 0;
	for ( track_p trk = first; trk; trk = GetNextTrack( trk ) ) {
		if ( IsTrackDeleted( trk ) ) {
			continue;
		}
		for ( EPINX_T ep = 0; ep < GetTrkEndPtCnt( trk ); ep++ ) {
			track_p other = GetTrkEndTrk( trk, ep );
			if ( other == NULL ) {
				continue;
			}
			(*connected)++;
			if ( GetTrkIndex( other ) < GetTrkIndex( first ) ) {
				(*outside)++;
			}
		}
	}
}

/**
 * Regression test for -Tclipboard:&lt;layout&gt;: Copy, Cut, Paste and Clone
 * on the whole layout, with Undo and Redo. Load the layout, save it as the
 * reference, select everything, then check that:
 * - Copy and Paste add a copy of every object, selected, and Undo takes it
 *   away again;
 * - Cut leaves nothing, Undo brings the layout back and Redo cuts it again;
 * - Clone puts a copy of every object at one offset from it, connected
 *   among themselves as the originals are and to none of the originals.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutClipboardTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL, * reference = NULL, * work = NULL;
	int nFail = 0;
	int count = RoundTripLoad( source );
	long selected;

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "clipboard", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &reference, dir, "reference.xtc", NULL );
	MakeFullpath( &work, dir, "work.xtc", NULL );
	if ( !SaveTracks( 1, &reference, NULL ) ) {
		lprintf( "  FAIL: can't save %s\n", reference );
		nFail++;
		goto done;
	}

	// Copy and Paste. The clipboard leaves out cars (ExportTracks()).
	SetAllTrackSelect( TRUE );
	selected = 0;
	track_p car;
	TRK_ITERATE( car ) {
		if ( GetTrkSelected( car ) && !QueryTrack( car, Q_ISTRAIN ) ) {
			selected++;
		}
	}
	if ( selected <= 0 ) {
		lprintf( "  FAIL: Select All selected nothing\n" );
		nFail++;
		goto done;
	}
	EditCopy( NULL );
	if ( !editStatus || access( clipBoardN, R_OK ) != 0 ) {
		lprintf( "  FAIL: Copy wrote no clipboard file\n" );
		nFail++;
		goto done;
	}
	EditPaste( NULL );
	if ( !editStatus || CheckpointTestCount() != count + selected ) {
		lprintf( "  FAIL: Paste of %ld objects gave %d, not %ld\n", selected,
		         CheckpointTestCount(), count + selected );
		nFail++;
	}
	if ( selectedTrackCount != selected ) {
		lprintf( "  FAIL: %ld of the %ld pasted objects are selected\n",
		         selectedTrackCount, selected );
		nFail++;
	}
	UndoUndo( NULL );
	if ( CheckpointTestCount() != count ) {
		lprintf( "  FAIL: Undo of Paste left %d objects, not %d\n",
		         CheckpointTestCount(), count );
		nFail++;
	}
	nFail += !ClipboardTestMatches( work, reference, "Paste and Undo" );

	// Cut, Undo, Redo. Delete, so Cut, only works in Select mode. Cars are
	// left out: Cut takes them off the layout, but Copy doesn't copy them.
	DoCommandB( I2VP( selectCmdInx ) );
	ClipboardTestSelectAll();
	EditCut( NULL );
	if ( !editStatus || CheckpointTestCount() != count - selected ) {
		lprintf( "  FAIL: Cut of %ld objects left %d, not %ld\n", selected,
		         CheckpointTestCount(), count - selected );
		nFail++;
	}
	UndoUndo( NULL );
	if ( CheckpointTestCount() != count ) {
		lprintf( "  FAIL: Undo of Cut gave %d objects, not %d\n",
		         CheckpointTestCount(), count );
		nFail++;
	}
	nFail += !ClipboardTestMatches( work, reference, "Cut and Undo" );
	UndoRedo( NULL );
	if ( CheckpointTestCount() != count - selected ) {
		lprintf( "  FAIL: Redo of Cut left %d objects, not %ld\n",
		         CheckpointTestCount(), count - selected );
		nFail++;
	}
	UndoUndo( NULL );

	// Clone: a copy of everything at one offset, connected as the original
	track_p last = NULL, trk;
	int connectedBefore, outsideBefore, connectedClone, outsideClone;
	TRK_ITERATE( trk ) {
		last = trk;
	}
	ClipboardTestConnections( GetFirstTrack(), &connectedBefore,
	                          &outsideBefore );
	ClipboardTestSelectAll();
	EditClone( NULL );

	if ( !editStatus || CheckpointTestCount() != count + selected ) {
		lprintf( "  FAIL: Clone of %ld objects gave %d, not %ld\n", selected,
		         CheckpointTestCount(), count + selected );
		nFail++;
	} else if ( last != NULL && GetNextTrack( last ) != NULL ) {
		track_p orig = GetFirstTrack();
		track_p clone = GetNextTrack( last );
		coOrd offset = zero;
		BOOL_T first = TRUE;
		int mismatch = 0;
		ClipboardTestConnections( clone, &connectedClone, &outsideClone );
		if ( connectedClone != connectedBefore || outsideClone != 0 ) {
			lprintf( "  FAIL: the clone has %d connected endpoints, %d of them to"
			         " the original; the original has %d\n", connectedClone,
			         outsideClone, connectedBefore );
			nFail++;
		}
		for ( ; orig && clone && orig != GetNextTrack( last );
		      orig = GetNextTrack( orig ), clone = GetNextTrack( clone ) ) {
			coOrd hi0, lo0, hi1, lo1;
			GetBoundingBox( orig, &hi0, &lo0 );
			GetBoundingBox( clone, &hi1, &lo1 );
			// A block or switch motor has no position of its own, only
			// its tracks or turnout. A switch motor's box is computed from
			// its turnout when it's read and doesn't follow when the
			// turnout moves (MoveSwitchMotor() is empty): a question for
			// the dev ML, not checked here.
			const char * type = GetTrkTypeName( orig );
			if ( strcmp( type, "BLOCK" ) == 0
			     || strcmp( type, "SWITCHMOTOR" ) == 0 ) {
				continue;
			}
			if ( first ) {
				offset.x = lo1.x - lo0.x;
				offset.y = lo1.y - lo0.y;
				first = FALSE;
			}
			if ( fabs( lo1.x - lo0.x - offset.x ) > 0.001
			     || fabs( lo1.y - lo0.y - offset.y ) > 0.001
			     || fabs( hi1.x - hi0.x - offset.x ) > 0.001
			     || fabs( hi1.y - hi0.y - offset.y ) > 0.001 ) {
				if ( mismatch++ == 0 ) {
					lprintf( "  FAIL: clone T%d [%0.3f %0.3f]-[%0.3f %0.3f] isn't at"
					         " the offset [%0.3f %0.3f] from T%d [%0.3f %0.3f]-[%0.3f %0.3f]\n",
					         GetTrkIndex( clone ), lo1.x, lo1.y, hi1.x, hi1.y,
					         offset.x, offset.y, GetTrkIndex( orig ),
					         lo0.x, lo0.y, hi0.x, hi0.y );
				}
			}
		}
		if ( mismatch ) {
			lprintf( "  FAIL: %d clones aren't at the offset\n", mismatch );
			nFail++;
		}
	}
	UndoUndo( NULL );
	nFail += !ClipboardTestMatches( work, reference, "Clone and Undo" );

done:
	free( dir );
	free( reference );
	free( work );
	MyFree( source );
	return nFail;
}

/**
 * Export the selection to path through File > Export, as if the user had
 * picked path in the file dialog.
 */
static void XtiTestExport( const char * path )
{
	wFilSelSetPlayback( path );
	DoExport( NULL );
}

/**
 * Import path through File > Import or Import Module.
 */
static void XtiTestImport( const char * path, BOOL_T module )
{
	wFilSelSetPlayback( path );
	if ( module ) {
		DoImportModule( NULL );
	} else {
		DoImportObjects( NULL );
	}
}

static const char * opsTestNames[] = { "rotate", "flip", "rescale", "move" };
#define OPS_TEST_COUNT (4)

/**
 * Select what the operations test moves: everything but the cars, which
 * would leave their track (ClipboardTestSelectAll()).
 */
static void OpsTestSelect( void )
{
	ClipboardTestSelectAll();
}

/**
 * Apply operation \a op of the operations test (OpsTestSelect()): Rotate 90
 * degrees, Flip in a vertical line, Rescale to 50 % or Move by (5, 3); with
 * \a back, the one that undoes it. Rescale shrinks first; a layout that
 * grows past the room's edge is moved back onto it (RescaleSelected()), so
 * LayoutOpsTest() first gives it a margin.
 */
static void OpsTestApply( int op, BOOL_T back, coOrd center )
{
	coOrd offset;
	OpsTestSelect();
	switch ( op ) {
	case 0:
		SelectedTracksRotate( center, back ? 270.0 : 90.0 );
		break;
	case 1:
		SelectedTracksFlip( center, 0.0 );
		break;
	case 2:
		RescaleSelectedByRatio( back ? 200.0 : 50.0 );
		break;
	default:
		offset.x = back ? -5.0 : 5.0;
		offset.y = back ? -3.0 : 3.0;
		SelectedTracksMove( offset );
		break;
	}
}

/** Whether two files have different contents; no messages. */
static BOOL_T OpsTestFilesDiffer( const char * path1, const char * path2 )
{
	FILE * f1 = fopen( path1, "r" );
	FILE * f2 = fopen( path2, "r" );
	BOOL_T differ = TRUE;
	if ( f1 && f2 ) {
		int c1, c2;
		do {
			c1 = getc( f1 );
			c2 = getc( f2 );
		} while ( c1 == c2 && c1 != EOF );
		differ = ( c1 != c2 );
	}
	if ( f1 ) {
		fclose( f1 );
	}
	if ( f2 ) {
		fclose( f2 );
	}
	return differ;
}

static char * OpsTestPath( const char * dir, const char * kind )
{
	char name[40];
	char * path = NULL;
	snprintf( name, sizeof name, "%s.expected", kind );
	MakeFullpath( &path, dir, name, NULL );
	return path;
}

/**
 * Regression test for -Tops:&lt;layout&gt;: Rotate, Flip, Rescale and Move of
 * every object but the cars (OpsTestSelect()), each followed by the one that
 * undoes it (Rotate back, Flip again, Rescale back to 100 %, Move back). Load
 * the layout, make the room bigger and move the layout away from its edges,
 * which Rescale would otherwise push it back from, then check that:
 * - each operation changes the layout, and the second of each pair gives it
 *   back. Not for Rescale: it turns about the centre of the selection's box,
 *   and the box of a sensor, signal or control doesn't scale, so the centre
 *   moves a little. Rescale has to keep that centre to within 1;
 * - Undo of the eight steps gives back each layout before it, and Redo the
 *   one after it.
 * Layouts are compared within the regression tolerances
 * (RegressionSnapshotCompare()), as the operations round to them.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutOpsTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL;
	char * before[OPS_TEST_COUNT] = { NULL };
	char * after[OPS_TEST_COUNT] = { NULL };
	char * back[OPS_TEST_COUNT] = { NULL };
	char name[40];
	int nFail = 0;
	int count = RoundTripLoad( source );
	int op, nDiff;
	coOrd lo, hi, center, room, margin;

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "ops", NULL );
	SafeCreateDir( dir );
	for ( op = 0; op < OPS_TEST_COUNT; op++ ) {
		snprintf( name, sizeof name, "%s-before", opsTestNames[op] );
		before[op] = OpsTestPath( dir, name );
		after[op] = OpsTestPath( dir, opsTestNames[op] );
		snprintf( name, sizeof name, "%s-back", opsTestNames[op] );
		back[op] = OpsTestPath( dir, name );
	}
	DoCommandB( I2VP( selectCmdInx ) );
	OpsTestSelect();
	if ( selectedTrackCount <= 0 ) {
		lprintf( "  FAIL: ops: Select All selected nothing\n" );
		nFail++;
		goto done;
	}
	// A margin of 10 all round, as one more Undo step before the eight
	GetSelectedBounds( &lo, &hi );
	room.x = hi.x - lo.x + 20.0;
	room.y = hi.y - lo.y + 20.0;
	if ( room.x < RoomSize.x ) {
		room.x = RoomSize.x;
	}
	if ( room.y < RoomSize.y ) {
		room.y = RoomSize.y;
	}
	SetRoomSize( room );
	margin.x = 10.0 - lo.x;
	margin.y = 10.0 - lo.y;
	SelectedTracksMove( margin );
	OpsTestSelect();
	GetSelectedBounds( &lo, &hi );
	center.x = ( lo.x + hi.x ) / 2.0;
	center.y = ( lo.y + hi.y ) / 2.0;

	for ( op = 0; op < OPS_TEST_COUNT; op++ ) {
		if ( !RegressionSnapshotWrite( before[op] ) ) {
			nFail++;
			goto done;
		}
		OpsTestApply( op, FALSE, center );
		if ( !RegressionSnapshotWrite( after[op] ) ) {
			nFail++;
			goto done;
		}
		if ( !OpsTestFilesDiffer( before[op], after[op] ) ) {
			lprintf( "  FAIL: ops: %s changed nothing\n", opsTestNames[op] );
			nFail++;
		}
		if ( strcmp( opsTestNames[op], "rescale" ) == 0 ) {
			// Rescale turns about the selection's centre, which stays,
			// to within the boxes that don't scale: an object with no box
			// of its own (a block's is never set) would pull it to (0,0)
			coOrd lo1, hi1, center1;
			OpsTestSelect();
			GetSelectedBounds( &lo1, &hi1 );
			center1.x = ( lo1.x + hi1.x ) / 2.0;
			center1.y = ( lo1.y + hi1.y ) / 2.0;
			if ( FindDistance( center, center1 ) > 1.0 ) {
				lprintf( "  FAIL: ops: rescale moved the selection's centre from"
				         " [%0.3f %0.3f] to [%0.3f %0.3f]\n", center.x, center.y,
				         center1.x, center1.y );
				nFail++;
			}
		}
		OpsTestApply( op, TRUE, center );
		if ( strcmp( opsTestNames[op], "rescale" ) != 0 ) {
			nDiff = RegressionSnapshotCompare( before[op] );
			if ( nDiff != 0 ) {
				lprintf( "  FAIL: ops: %s and back left %d objects different\n",
				         opsTestNames[op], nDiff );
				nFail++;
			}
		}
		if ( !RegressionSnapshotWrite( back[op] ) ) {
			nFail++;
			goto done;
		}
	}

	for ( op = OPS_TEST_COUNT - 1; op >= 0; op-- ) {
		UndoUndo( NULL );
		nDiff = RegressionSnapshotCompare( after[op] );
		if ( nDiff != 0 ) {
			lprintf( "  FAIL: ops: Undo of %s back left %d objects different\n",
			         opsTestNames[op], nDiff );
			nFail++;
		}
		UndoUndo( NULL );
		nDiff = RegressionSnapshotCompare( before[op] );
		if ( nDiff != 0 ) {
			lprintf( "  FAIL: ops: Undo of %s left %d objects different\n",
			         opsTestNames[op], nDiff );
			nFail++;
		}
	}
	for ( op = 0; op < OPS_TEST_COUNT; op++ ) {
		UndoRedo( NULL );
		nDiff = RegressionSnapshotCompare( after[op] );
		if ( nDiff != 0 ) {
			lprintf( "  FAIL: ops: Redo of %s left %d objects different\n",
			         opsTestNames[op], nDiff );
			nFail++;
		}
		UndoRedo( NULL );
		nDiff = RegressionSnapshotCompare( back[op] );
		if ( nDiff != 0 ) {
			lprintf( "  FAIL: ops: Redo of %s back left %d objects different\n",
			         opsTestNames[op], nDiff );
			nFail++;
		}
	}
	lprintf( "ops: %s: %d failed checks\n", source, nFail );

done:
	for ( op = 0; op < OPS_TEST_COUNT; op++ ) {
		free( before[op] );
		free( after[op] );
		free( back[op] );
	}
	free( dir );
	MyFree( source );
	return nFail;
}

/**
 * Regression test for -Txti:&lt;layout&gt;: File > Export and Import of the
 * .xti format. Load the layout, save it as the reference, select every object
 * but the cars and export them, then check that:
 * - imported into an empty layout, every object comes back, selected, and
 *   exporting them again gives the same file: an export holds positions
 *   relative to the selection, so that is the same objects at the same
 *   places relative to each other;
 * - imported into the layout itself, the copies get new indexes, connect
 *   among themselves as the originals do and to none of them, and Undo
 *   gives back the layout as saved;
 * - imported as a module, they go on one new layer, named after the file
 *   and marked as a module.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutXtiTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * dir = NULL, * reference = NULL, * work = NULL;
	char * export1 = NULL, * export2 = NULL;
	int nFail = 0;
	int count = RoundTripLoad( source );
	long selected = 0;
	track_p trk, last = NULL;

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	MakeFullpath( &dir, workingDir, "xti", NULL );
	SafeCreateDir( dir );
	MakeFullpath( &reference, dir, "reference.xtc", NULL );
	MakeFullpath( &work, dir, "work.xtc", NULL );
	// The name is longer than a layer name, which the module's layer is
	// named after: "Module - <file>" was written into an 80-byte buffer
	// with sprintf() (Development Issues #127)
	MakeFullpath( &export1, dir,
	              "export1-a-module-file-whose-name-is-longer-than-a-layer-name"
	              "-can-hold.xti", NULL );
	MakeFullpath( &export2, dir, "export2.xti", NULL );
	if ( !SaveTracks( 1, &reference, NULL ) ) {
		lprintf( "  FAIL: can't save %s\n", reference );
		nFail++;
		goto done;
	}

	ClipboardTestSelectAll();
	selected = selectedTrackCount;
	XtiTestExport( export1 );
	if ( access( export1, R_OK ) != 0 ) {
		lprintf( "  FAIL: Export wrote no file\n" );
		nFail++;
		goto done;
	}

	// Into an empty layout, and out again
	CheckpointTestClear();
	XtiTestImport( export1, FALSE );
	if ( CheckpointTestCount() != selected || selectedTrackCount != selected ) {
		lprintf( "  FAIL: Import into an empty layout gave %d objects, %ld"
		         " selected, not %ld\n", CheckpointTestCount(), selectedTrackCount,
		         selected );
		nFail++;
	}
	XtiTestExport( export2 );
	if ( !SavedLayoutsMatch( export1, export2 ) ) {
		lprintf( "  FAIL: exporting the imported objects gave another file\n" );
		nFail++;
	}

	// Into the layout itself
	if ( RoundTripLoad( reference ) != count ) {
		lprintf( "  FAIL: can't reload %s\n", reference );
		nFail++;
		goto done;
	}
	TRK_ITERATE( trk ) {
		last = trk;
	}
	int connectedBefore, outsideBefore, connectedImport, outsideImport;
	ClipboardTestConnections( GetFirstTrack(), &connectedBefore, &outsideBefore );
	XtiTestImport( export1, FALSE );
	if ( CheckpointTestCount() != count + selected
	     || selectedTrackCount != selected ) {
		lprintf( "  FAIL: Import into the layout gave %d objects, %ld selected;"
		         " expected %ld, %ld\n", CheckpointTestCount(), selectedTrackCount,
		         count + selected, selected );
		nFail++;
	} else if ( last != NULL && GetNextTrack( last ) != NULL ) {
		ClipboardTestConnections( GetNextTrack( last ), &connectedImport,
		                          &outsideImport );
		// Cars aren't exported: their couplings to each other aren't either
		int connectedCars = 0;
		TRK_ITERATE( trk ) {
			if ( trk == GetNextTrack( last ) ) {
				break;
			}
			if ( QueryTrack( trk, Q_ISTRAIN ) ) {
				for ( EPINX_T ep = 0; ep < GetTrkEndPtCnt( trk ); ep++ ) {
					if ( GetTrkEndTrk( trk, ep ) ) {
						connectedCars++;
					}
				}
			}
		}
		if ( connectedImport != connectedBefore - connectedCars
		     || outsideImport != 0 ) {
			lprintf( "  FAIL: the import has %d connected endpoints, %d of them"
			         " to the layout; the layout has %d without cars\n",
			         connectedImport, outsideImport,
			         connectedBefore - connectedCars );
			nFail++;
		}
	}
	UndoUndo( NULL );
	if ( CheckpointTestCount() != count ) {
		lprintf( "  FAIL: Undo of Import left %d objects, not %d\n",
		         CheckpointTestCount(), count );
		nFail++;
	}
	nFail += !ClipboardTestMatches( work, reference, "Import and Undo" );

	// As a module
	if ( RoundTripLoad( reference ) != count ) {
		lprintf( "  FAIL: can't reload %s\n", reference );
		nFail++;
		goto done;
	}
	TRK_ITERATE( trk ) {
		last = trk;
	}
	XtiTestImport( export1, TRUE );
	if ( CheckpointTestCount() != count + selected ) {
		lprintf( "  FAIL: Import Module gave %d objects, not %ld\n",
		         CheckpointTestCount(), count + selected );
		nFail++;
	} else if ( last != NULL && GetNextTrack( last ) != NULL ) {
		unsigned int layer = GetTrkLayer( GetNextTrack( last ) );
		char expected[STR_SIZE];
		int elsewhere = 0;
		snprintf( expected, sizeof expected, _( "Module - %s" ),
		          FindFilename( export1 ) );
		// cut as a layer name is
		expected[STR_SHORT_SIZE - 1] = '\0';
		for ( trk = GetNextTrack( last ); trk; trk = GetNextTrack( trk ) ) {
			if ( !IsTrackDeleted( trk ) && GetTrkLayer( trk ) != layer ) {
				elsewhere++;
			}
		}
		if ( elsewhere ) {
			lprintf( "  FAIL: %d imported objects aren't on the module's layer\n",
			         elsewhere );
			nFail++;
		}
		if ( strcmp( GetLayerName( layer ), expected ) != 0
		     || !GetLayerModule( layer ) ) {
			lprintf( "  FAIL: the module's layer %u is \"%s\"%s, not a module"
			         " layer \"%s\"\n", layer + 1, GetLayerName( layer ),
			         GetLayerModule( layer ) ? " (module)" : "", expected );
			nFail++;
		}
	}

done:
	free( dir );
	free( reference );
	free( work );
	free( export1 );
	free( export2 );
	MyFree( source );
	return nFail;
}

/**
 * Regression test for -Tdescribe:&lt;layout&gt;: load a layout, then open
 * Properties on every object and press Done without changing anything
 * (DescribeAllTracks()). No dialog may start an Undo step, and every object
 * has to match what it was before, as the demo regression check compares
 * them (CheckRegressionResult()). Drawn objects are compared by where they
 * are, not by how they're stored: Properties stores a drawn object's
 * rotation in its points, which doesn't move it (CompareDraw()).
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutDescribeTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * expected = NULL;
	int nFail = 0;
	int count = RoundTripLoad( source );

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	lprintf( "%s: %d tracks\n", source, count );
	// Start from a saved and reloaded copy, so the layout in memory holds
	// only what a layout file can: a turntable, for one, keeps endpoints
	// without a track that it doesn't write.
	char * saved = NULL;
	MakeFullpath( &saved, workingDir, "describe.xtc", NULL );
	if ( !SaveTracks( 1, &saved, NULL ) || RoundTripLoad( saved ) <= 0 ) {
		lprintf( "  FAIL: can't save and reload %s\n", saved );
		free( saved );
		MyFree( source );
		return 1;
	}
	free( saved );
	MakeFullpath( &expected, workingDir, "describe.expected", NULL );
	FILE * f = FOpenWriteRestricted( expected );
	if ( f == NULL ) {
		lprintf( "  FAIL: can't write %s\n", expected );
		nFail++;
	} else {
		// Written and read back in the C locale, as a layout file is: with a
		// decimal-comma locale (de_DE) the numbers came out as 2,42 and were
		// read back into the wrong fields (dev ML #4641)
		SetCLocale();
		WriteTracks( f, FALSE );
		fprintf( f, "REGRESSION END\n" );
		fclose( f );
		SetUserLocale();

		int nUndo = DescribeAllTracks();
		if ( nUndo > 0 ) {
			lprintf( "  FAIL: %d dialogs started an Undo step\n", nUndo );
			nFail++;
		}
		// Reading the expected objects mustn't record them for Undo, as
		// playback, where the demo check runs, doesn't either
		UndoSuspend();
		paramFile = fopen( expected, "r" );
		paramLineNum = 0;
		SetCLocale();
		int nDiff = CheckRegressionResult( PARAMVERSION, expected, TRUE );
		SetUserLocale();
		if ( paramFile ) {
			fclose( paramFile );
			paramFile = NULL;
		}
		UndoResume();
		if ( nDiff != 0 ) {
			lprintf( "  FAIL: %d objects changed\n", nDiff );
			nFail++;
		}
	}
	free( expected );
	MyFree( source );
	return nFail;
}

/**
 * Regression test for -Texport:&lt;layout&gt;: load a layout, then print it to
 * export.pdf and export it to export.svg, export.dxf and export.png, and with
 * the snap grid shown to export-grid.png, in the
 * working directory, through the normal code, and import the DXF file back.
 * tools/check-export-test.sh checks the files. A bitmap export to export.bmp,
 * a name the bitmap export can't write, has to fail without writing a file;
 * RegressionTests.cmake checks which notice it showed.
 *
 * \param pathName IN the layout
 * \return number of failed checks
 */
EXPORT int LayoutExportTest( const char * pathName )
{
	char * source = MyStrdup( pathName );
	char * pdf = NULL, * svg = NULL, * dxf = NULL, * png = NULL;
	char * bmp = NULL, * gridPng = NULL;
	int nFail = 0;
	int count = RoundTripLoad( source );

	if ( count <= 0 ) {
		MyFree( source );
		return 1;
	}
	MakeFullpath( &pdf, workingDir, "export.pdf", NULL );
	MakeFullpath( &svg, workingDir, "export.svg", NULL );
	MakeFullpath( &dxf, workingDir, "export.dxf", NULL );
	MakeFullpath( &png, workingDir, "export.png", NULL );
	MakeFullpath( &bmp, workingDir, "export.bmp", NULL );
	MakeFullpath( &gridPng, workingDir, "export-grid.png", NULL );

	PrintAllPagesToFile( pdf );
	if ( !ExportBitmapToFile( png ) ) {
		lprintf( "  FAIL: bitmap export\n" );
		nFail++;
	}
	/* With the snap grid shown, each grid dot is a 2.5 pixel square; the
	 * check compares this bitmap with export.png (Development Issues #82) */
	SetSnapGridForTest( TRUE );
	if ( !ExportBitmapToFile( gridPng ) ) {
		lprintf( "  FAIL: bitmap export with the snap grid shown\n" );
		nFail++;
	}
	SetSnapGridForTest( FALSE );
	remove( bmp );
	if ( ExportBitmapToFile( bmp ) ) {
		lprintf( "  FAIL: bitmap export to a .bmp file reported success\n" );
		nFail++;
	}
	if ( access( bmp, F_OK ) == 0 ) {
		lprintf( "  FAIL: bitmap export wrote a .bmp file\n" );
		nFail++;
	}
#if XTRKCAD_CREATE_SVG
	if ( !ExportSVGToFile( svg ) ) {
		lprintf( "  FAIL: SVG export\n" );
		nFail++;
	}
#endif
	SetAllTrackSelect( TRUE );
	if ( !ExportDxfToFile( dxf ) ) {
		lprintf( "  FAIL: DXF export\n" );
		nFail++;
	}
	SetAllTrackSelect( FALSE );

	track_p trk;
	int countImported = 0;
	if ( !ImportDxfFromFile( dxf ) ) {
		lprintf( "  FAIL: DXF import\n" );
		nFail++;
	}
	TRK_ITERATE( trk ) {
		countImported++;
	}
	if ( countImported <= count ) {
		lprintf( "  FAIL: DXF import added nothing: %d tracks before, %d after\n",
		         count, countImported );
		nFail++;
	}

	free( pdf );
	free( svg );
	free( dxf );
	free( png );
	free( bmp );
	free( gridPng );
	MyFree( source );
	return nFail;
}

EXPORT void FileInit( void )
{
	libDir = wGetAppLibDir();
	CHECK( libDir );
	workingDir = wGetAppWorkDir();
	CHECK( workingDir );

	SetLayoutFullPath( "", FALSE );
	MakeFullpath(&clipBoardN, workingDir, sClipboardF, NULL);
	LocaleInit();

	log_timereadfile = LogFindIndex( "timereadfile" );
}
