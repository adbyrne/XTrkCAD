/** \file archive.c
 *   ARCHIVE PROCESSING
 */

/*  XTrkCad - Model Railroad CAD
 *  Copyright (C) 2018 Adam Richards and Martin Fischer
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

#include <fcntl.h>

#include <zip.h>

#include "archive.h"
#include "directory.h"
#include "dynstring.h"
#include "misc.h"
#include "paths.h"
#include "utf8convert.h"
#include "common-ui.h"
#include "fileio.h"
#include "savefile.h"

/** @logcmd @showrefby `zip=n` `archive.c` — per-entry detail while writing a zip archive
 * (`CreateArchive`) or unpacking one (`UnpackArchiveFor`), and the manifest's
 * layout and background image (`manifest.c`) */
int log_zip = 0;
static BOOL_T log_zipInitted = FALSE;

/** Look up the zip log category (-d zip) on first use */
static void ZipLogInit(void)
{
	if ( !log_zipInitted ) {
		log_zip = LogFindIndex( "zip" );
		log_zipInitted = TRUE;
	}
}

//char *
//NativeToUtf8(const char *nativeString)
//{
//
//#ifdef XINDOWS
//
//	int cnt = 2 * (strlen(nativeString) + 1);
//	char *tempBuffer = MyMalloc( cnt );
//	char *destBuffer = MyMalloc( cnt );
//
//	//// find the
//	//cnt = MultiByteToWideChar(CP_ACP,
//	//	0,
//	//	nativeString,
//	//	-1,
//	//	tempBuffer,
//	//	0);
//
//	//tempBuffer = realloc(tempBuffer, cnt * 2 + 4);
//
//	// convert to wide character (UTF16)
//	MultiByteToWideChar(CP_ACP,
//		0,
//		nativeString,
//		-1,
//		(LPWSTR)tempBuffer,
//		cnt);
//
//	// convert from wide char to UTF-8
//	WideCharToMultiByte(CP_UTF8,
//		0,
//		(LPCWCH)tempBuffer,
//		-1,
//		(LPSTR)destBuffer,
//		cnt,
//		NULL,
//		NULL);
//
//	MyFree(tempBuffer);
//#else
//	char * destBuffer = MyStrdup(nativeString);
//#endif
//
//	return(destBuffer);
//}

/**
 * Create the full path for temporary directories used in zip archive operations
 *
 * \param op archive operation
 * \return pointer to full path, must be free'd by caller
 */

char *
GetZipDirectoryName(enum ArchiveOps op)
{
	char *opDesc;
	char *directory;
	DynString zipDirectory;

	DynStringMalloc(&zipDirectory, 0);

	switch (op) {
	case ARCHIVE_READ:
		opDesc = "in";
		break;
	case ARCHIVE_WRITE:
		opDesc = "out";
		break;
	default:
		opDesc = "err";
		break;
	}

	DynStringPrintf(&zipDirectory,
	                "%s" FILE_SEP_CHAR "zip_%s.%d",
	                workingDir,
	                opDesc,
	                getpid());

	directory = strdup(DynStringToCStr(&zipDirectory));
	DynStringFree(&zipDirectory);
	return (directory);
}

/*****************************************************************************
 * Add directory to archive
 *
 * \param[in] zip 		The open zip archive handle
 * \param[in] dir_path 	The path to add
 * \param[in] prefix 	The prefix in the archive
 *
 * \returns 	TRUE if OK
 */

BOOL_T AddDirectoryToArchive(
        struct zip * za,
        const char * dir_path,
        const char * prefix)
{

	char *full_path;
	char *arch_path;
	DIR *dir;
	const char * buf;
	struct stat stat_path, stat_entry;
	struct dirent *entry;

	zip_source_t * zt;

	// stat for the path
	stat(dir_path, &stat_path);

	// if path does not exists or is not dir - exit with status -1
	if (S_ISDIR(stat_path.st_mode) == 0) {
		NoticeMessage(MSG_NOT_DIR_FAIL,
		              _("Continue"), NULL, dir_path);
		return FALSE;
	}

	// if not possible to read the directory for this user
	dir = opendir(dir_path);
	if (dir == NULL) {
		NoticeMessage(MSG_OPEN_DIR_FAIL,
		              _("Continue"), NULL, dir_path);
		return FALSE;
	}

	// iteration through entries in the directory
	while ((entry = readdir(dir)) != NULL) {
		// skip entries "." and ".."
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		// determinate a full path of an entry
		MakeFullpath(&full_path, dir_path, entry->d_name, NULL);

		// stat for the entry
		stat(full_path, &stat_entry);

		if (prefix && prefix[0]) {
			MakeFullpath(&arch_path, prefix, entry->d_name, NULL);
		} else {
			MakeFullpath(&arch_path, entry->d_name, NULL);
		}

		// recursively add a nested directory
		if (S_ISDIR(stat_entry.st_mode) != 0) {
			zip_int64_t index = zip_dir_add(za, arch_path, 0);
			if (index < 0) {
				zip_error_t  *ziperr = zip_get_error(za);
				buf = zip_error_strerror(ziperr);
				NoticeMessage(MSG_ZIP_DIR_ADD_FAIL,
				              _("Continue"), NULL, arch_path, buf);
			} else {
				// Give every entry its time explicitly: without it libzip
				// 1.11 reads an uninitialized variable for a directory
				// entry in zip_close() (add_data(), have_dos_time)
				zip_file_set_mtime(za, index, stat_entry.st_mtime, 0);
				LOG(log_zip, 1, ("Zip-Added Directory %s \n", arch_path))
			}

			if (AddDirectoryToArchive(za, full_path, arch_path) != TRUE) {
				free(full_path);
				free(arch_path);
				closedir(dir);
				return FALSE;
			}
			free(arch_path);
			free(full_path);
			continue;
		} else {
			char *archPathUtf8 = MyStrdup(arch_path);
			char *fullPathUtf8 = MyStrdup(full_path);
#ifdef UTFCONVERT
			archPathUtf8 = Convert2UTF8(archPathUtf8);
			fullPathUtf8 = Convert2UTF8(fullPathUtf8);
			ConvertPathForward(archPathUtf8);
#endif // UTFCONVERT
			zip_int64_t index;
			zt = zip_source_file(za, fullPathUtf8, 0, -1);
			index = zip_file_add(za, archPathUtf8, zt, ZIP_FL_ENC_UTF_8);
			if (index == -1) {
				zip_error_t  *ziperr = zip_get_error(za);
				buf = zip_error_strerror(ziperr);
				NoticeMessage(MSG_ZIP_FILE_ADD_FAIL, _("Continue"), NULL, full_path, arch_path,
				              buf);
				free(full_path);
				free(arch_path);
				MyFree(fullPathUtf8);
				MyFree(archPathUtf8);
				closedir(dir);
				return FALSE;
			}
			zip_file_set_mtime(za, index, stat_entry.st_mtime, 0);
			MyFree(fullPathUtf8);
			MyFree(archPathUtf8);
			LOG(log_zip, 1, ("Zip-Added File %s \n", full_path))
		}
		free(arch_path);
		free(full_path);
	}

	closedir(dir);
	return TRUE;
}

/***********************************************************************
 * Create Archive
 *
 * Pack the folder \a dir_path into the archive \a fileName. The archive is
 * built as \<fileName\>.tmp next to the file it replaces (the file a
 * symbolic link points to), then put in place in one step
 * (SaveFileReplace()): if anything fails, the old archive is as it was
 * (Development Issues #125).
 *
 * \param[in] dir_path The folder to pack
 * \param[in] fileName The name of the archive
 * \param[in] backup TRUE to keep the previous archive as \<fileName\>.bak
 *
 * \return TRUE if ok
 */

BOOL_T CreateArchive(
        const char * dir_path,
        const char * fileName,
        BOOL_T backup)
{
	struct zip *za;
	int err;
	zip_error_t error;
	BOOL_T ok = FALSE;

	ZipLogInit();
	char * target = SaveFileTarget(fileName);
	char * temp = SaveFileSibling(target, ".tmp");
	char * backupName = backup ? SaveFileSibling(target, ".bak") : NULL;
	char * archiveUtf8 = MyStrdup(temp);
#ifdef UTFCONVERT
	archiveUtf8 = Convert2UTF8(archiveUtf8);
#endif // UTFCONVERT

	// Left by an interrupted save. Creating it first also tells whether the
	// folder takes a new file at all, before libzip only finds out at the end.
	remove(temp);
	FILE * probe = FOpenWriteRestrictedBinary(temp);
	if (probe == NULL) {
		NoticeMessage(MSG_SAVE_TEMP_FAIL, _("Ok"), NULL, fileName,
		              strerror(errno));
		goto done;
	}
	fclose(probe);
	remove(temp);

	za = zip_open(archiveUtf8, ZIP_CREATE | ZIP_TRUNCATE, &err);
	if (za == NULL) {
		zip_error_init_with_code(&error, err);
		NoticeMessage(MSG_ZIP_CREATE_FAIL, _("Continue"), NULL, archiveUtf8,
		              zip_error_strerror(&error));
		zip_error_fini(&error);
		goto done;
	}
	LOG(log_zip, 1, ("Zip-Started Archive %s \n", temp))

	if (AddDirectoryToArchive(za, dir_path, "") != TRUE) {
		// It told the user what failed; don't write a partial archive
		zip_discard(za);
		goto done;
	}

	if (zip_close(za) == -1) {
		NoticeMessage(MSG_ZIP_CLOSE_FAIL, _("Continue"), NULL, archiveUtf8,
		              zip_strerror(za));
		zip_discard(za);
		goto done;
	}

	if (SaveTestFault(SAVE_FAULT_MOVE)) {
		// LayoutSaveTest(): moving it into place fails
		errno = EACCES;
	} else if (SaveFileReplace(temp, target, backupName) == 0) {
		LOG(log_zip, 1, ("Zip-Moved Archive to %s \n", target))
		ok = TRUE;
		goto done;
	}
	NoticeMessage(MSG_SAVE_REPLACE_FAIL, _("Ok"), NULL, strerror(errno),
	              fileName);

done:
	if (!ok) {
		remove(temp);
	}
	free(target);
	free(temp);
	free(backupName);
	MyFree(archiveUtf8);
	return ok;
}

/**************************************************************************
 * Unpack_Archive_for
 *
 * \param[in] pathName the name of the archive
 * \param[in] fileName just the filename and extension of the layout
 * \param[in] tempDir The directory to use to unpack into
 *
 * \returns TRUE if all worked
 */
BOOL_T UnpackArchiveFor(
        const char * pathName,  /*Full name of archive*/
        const char * fileName,  /*Layout name and extension */
        const char * tempDir,   /*Directory to unpack into */
        BOOL_T file_only)
{
	char *dirName;
	struct zip *za;
	struct zip_file *zf;
	struct zip_stat sb;
	char buf[100];
	zip_error_t error;
	int err;
	int i;
	int64_t len;
	FILE  *fd;
	long long sum;

	ZipLogInit();
	char *destBuffer = MyStrdup(pathName);
#ifdef UTFCONVERT
	destBuffer = Convert2UTF8(destBuffer);
#endif // UTFCONVERT


	za = zip_open(destBuffer, 0, &err);
	if (za == NULL) {
		zip_error_init_with_code(&error, err);
		NoticeMessage(MSG_ZIP_OPEN_FAIL, _("Continue"), NULL, pathName,
		              zip_error_strerror(&error));
		fprintf(stderr, "xtrkcad: can't open xtrkcad zip archive `%s': %s \n",
		        pathName, zip_error_strerror(&error));
		zip_error_fini(&error);

		MyFree(destBuffer);
		return FALSE;
	}

	for (i = 0; i < zip_get_num_entries(za, 0); i++) {
		if (zip_stat_index(za, i, 0, &sb) == 0) {
			len = strlen(sb.name);

			LOG(log_zip, 1, ("================= \n"))
			LOG(log_zip, 1, ("Zip-Name [%s] \n", sb.name))
			LOG(log_zip, 1, ("Zip-Size [%llu] \n", sb.size))
			LOG(log_zip, 1, ("Zip-mtime [%u] \n", (unsigned int)sb.mtime))

			if (sb.name[len - 1] == '/' && !file_only) {
				MakeFullpath(&dirName, tempDir, &sb.name[0], NULL);
				if (SafeCreateDir(dirName) != TRUE) {
					free(dirName);
					return FALSE;
				}
				free(dirName);
			} else {
				zf = zip_fopen_index(za, i, 0);
				if (!zf) {
					NoticeMessage(MSG_ZIP_INDEX_FAIL, _("Continue"), NULL,
					              pathName, zip_strerror(za));
					fprintf(stderr, "xtrkcad zip archive open index error \n");
					return FALSE;
				}

				if (file_only) {
					if (strncmp(sb.name, fileName, strlen(fileName)) != 0) {
						continue; /* Ignore any other files than the one we asked for */
					}
				}
				MakeFullpath(&dirName, tempDir, &sb.name[0], NULL);
#ifdef UTFCONVERT
				ConvertUTF8ToSystem(dirName);
#endif // UTFCONVERT
				fd = fopen(dirName, "wb");
				if (!fd) {
					NoticeMessage(MSG_ZIP_FILE_OPEN_FAIL, _("Continue"), NULL, dirName,
					              strerror(errno));
					free(dirName);
					return FALSE;
				}

				sum = 0;
				while (sum != (long long)sb.size) {
					len = zip_fread(zf, buf, 100);
					if (len < 0) {
						NoticeMessage(MSG_ZIP_READ_FAIL, _("Continue"), NULL, dirName, &sb.name[0]);
						free(dirName);
						fclose(fd);
						return FALSE;
					}
					fwrite(buf, 1, (unsigned int)len, fd);
					sum += len;
				}
				fclose(fd);
				free(dirName);
				zip_fclose(zf);
			}
		} else {
			LOG(log_zip, 1, ("Zip-Unknown File[%s] Line[%d] \n", __FILE__, __LINE__))
		}
	}

	MyFree(destBuffer);

	if (zip_close(za) == -1) {
		NoticeMessage(MSG_ZIP_CLOSE_FAIL, _("Continue"), NULL, dirName, &sb.name[0]);
		return FALSE;
	}
	return TRUE;
}

/**
 * Is a string well-formed UTF-8? wIsUTF8() is only built on Windows.
 *
 * \param[in] s the string
 *
 * \returns TRUE if it is
 */
static BOOL_T ArchiveNameIsUTF8(const char * s)
{
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		int n;
		unsigned int c = *p;
		if (c < 0x80) {
			p++;
			continue;
		} else if (c >= 0xC2 && c <= 0xDF) {
			n = 1;
		} else if (c >= 0xE0 && c <= 0xEF) {
			n = 2;
		} else if (c >= 0xF0 && c <= 0xF4) {
			n = 3;
		} else {
			return FALSE;
		}
		p++;
		for (int i = 0; i < n; i++, p++) {
			if ((*p & 0xC0) != 0x80) {
				return FALSE;
			}
		}
	}
	return TRUE;
}

/**************************************************************************
 * Check that an archive holds an entry by its UTF-8 name, and that every
 * entry's name is UTF-8. libzip takes file names as UTF-8, on Windows too, so
 * names in the system code page have to be converted before they go into an
 * archive. Used by the background regression test (LayoutBackgroundTest()).
 *
 * \param[in] pathName the archive, a file name in the system code page
 * \param[in] entryUtf8 the entry to find, in UTF-8, '/' between directories
 *
 * \returns TRUE if the entry is there and every name is UTF-8
 */
BOOL_T ArchiveHasUTF8Entry(
        const char * pathName,
        const char * entryUtf8)
{
	struct zip *za;
	int err;
	BOOL_T ok = TRUE;
	char *archiveUtf8 = MyStrdup(pathName);
#ifdef UTFCONVERT
	archiveUtf8 = Convert2UTF8(archiveUtf8);
#endif // UTFCONVERT

	za = zip_open(archiveUtf8, ZIP_RDONLY, &err);
	MyFree(archiveUtf8);
	if (za == NULL) {
		return FALSE;
	}
	for (zip_int64_t i = 0; i < zip_get_num_entries(za, 0); i++) {
		// The name as stored, not converted from what libzip guesses it is
		const char *name = zip_get_name(za, (zip_uint64_t)i, ZIP_FL_ENC_RAW);
		if (name == NULL || !ArchiveNameIsUTF8(name)) {
			ok = FALSE;
		}
	}
	if (zip_name_locate(za, entryUtf8, ZIP_FL_ENC_RAW) < 0) {
		ok = FALSE;
	}
	zip_discard(za);
	return ok;
}
