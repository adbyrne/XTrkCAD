/** \file fileio.h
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

#ifndef FILEIO_H
#define FILEIO_H

#include "common.h"

extern FILE * paramFile;
extern char *paramFileName;
extern wIndex_t paramLineNum;
extern char paramLine[STR_HUGE_SIZE];
extern char * curContents;
extern char * curSubContents;
#define PARAM_DEMO (-1)

typedef void (*playbackProc_p)( char * );
typedef BOOL_T (*readParam_t) ( char * );
typedef BOOL_T (*deleteParam_t) (void *param);

extern const char * workingDir;
extern const char * libDir;

extern wBool_t bReadOnly;

#define PARAM_CUSTOM	(-2)
#define PARAM_LAYOUT	(-3)
extern int curParamFileIndex;

extern unsigned long playbackTimer;

extern wBool_t executableOk;

#define ZIPFILETYPEEXTENSION "xtce"

#define PARAM_SUBDIR "params"

#define LAYOUTPATHKEY "layout"
#define BITMAPPATHKEY "bitmap"
#define BACKGROUNDPATHKEY "images"
#define DXFPATHKEY "dxf"
#define SVGPATHKEY "svg"
#define PARTLISTPATHKEY "parts"
#define CARSPATHKEY "cars"
#define PARAMETERPATHKEY "params"
#define MACROPATHKEY "macro"
#define CUSTOMPATHKEY "custom"
#define ARCHIVEPATHKEY "archive"
#define REPORTPATHKEY "reports"

typedef struct {
	char * name;
	readParam_t proc;
} paramProc_t;
extern dynArr_t paramProc_da;
#define paramProc(N) DYNARR_N( paramProc_t, paramProc_da, N )

char * GetNextLine( void );

#define END_TRK_FILE	"END$TRACKS"
#define END_BLOCK	"END$BLOCK"
#define END_SIGNAL	"END$SIGNAL"
#define END_SEGS	"END$SEGS"
#define END_MESSAGE	"END$MESSAGE"
wBool_t IsEND( const char * sEnd );

BOOL_T GetArgs( char *, const char *, ... );
char * ReadMultilineText();
BOOL_T ParseRoomSize( char *, coOrd * );
int InputError( const char *, BOOL_T, ... );
void SyntaxError( char *, wIndex_t, wIndex_t );

void AddParam( char *name, readParam_t proc );

FILE * OpenCustom( const char * );
FILE * FOpenAppendRestricted( const char * path );
FILE * FOpenWriteRestricted( const char * path );
FILE * FOpenWriteRestrictedBinary( const char * path );

void SetWindowTitle( void );
char * PutTitle( char * cp );

void ParamFileListLoad(int paramFileCnt, dynArr_t *paramFiles);
void DoParamFiles(void * unused);

int LoadTracks( int cnt, char **fileName, void *data );
int LoadLayout( const char * path, BOOL_T keepBackground, BOOL_T isExample );
BOOL_T GetLastLayoutExample( void );

void AddToRecentFiles(const char* displayFileName, const char* fullFileName);

void SaveRecentFileList();

void SaveState( void );
void DoSave( void * doAfterSaveVP );
void DoSaveAs( void * doAfterSaveVP );
void DoLoad( void );
void DoExamples( void );
void DoRevert( void * unused );
void DoFileList( int, const char *, void * );
void TryCheckPoint( void );
void ResetCheckPointCounts( void );
void CleanupCheckpointFiles( void );
void CleanupTempArchive( void );
int ExistsCheckpoint( void );
int LoadCheckpoint( BOOL_T );
void DoImportObjects( void * typeVP );
void DoImportModule( void * typeVP );
void DoImportDxf( void * unused );
void DoExport( void * unused );
void DoExportDxf( void * unused );
BOOL_T ExportDxfToFile( char * pathName );
BOOL_T ImportDxfFromFile( char * pathName );
int LayoutDxfImportTest( const char * pathName );
BOOL_T ExportBitmapToFile( char * pathName );
#if XTRKCAD_CREATE_SVG
void DoExportSVG( void * unused );
BOOL_T ExportSVGToFile( char * pathName );
#endif
extern wBool_t editStatus; // Status of last Edit* command
void EditCopy( void * unused );
void EditCut( void * unused );
void EditPaste( void * unused );
void EditClone( void * unused );


void DoRecord( void * );
void AddPlaybackProc( const char *, playbackProc_p, void * );
void PlaybackFail( const char * what );
EXPORT void TakeSnapshot( drawCmd_p );
void PlaybackMessage( char * );
void DoPlayBack( void * );
int MyGetKeyState( void );

// int RegLevel( void );
// void ReadKey( void );
// void PopupRegister( void * );

void LoadFileList( void );
void FileInit( void );

BOOL_T ReadTrackFile(const char* pathName, const char* fileName,
                     BOOL_T full, BOOL_T noSetCurDir, BOOL_T complain);

BOOL_T MacroInit( void );

int Copyfile( const char * fn1, const char * fn2);

/** Faults the save test (-Tsave:, LayoutSaveTest()) makes a save run into */
enum saveTestFault_e {
	SAVE_FAULT_NONE,        ///< none, as outside the test
	SAVE_FAULT_WRITE,       ///< the disk fills up halfway through the file
	SAVE_FAULT_MOVE         ///< a .xtce archive can't be moved into place
};
BOOL_T SaveTestFault( enum saveTestFault_e fault );
void SetCLocale();
void SetUserLocale();
void LocaleInit();

// Parameter file search
void DoSearchParams(void * unused);

#endif
