/** \file sysinfo.c
 * Collect info about runtime environment
*/

/*  XTrkCad - Model Railroad CAD
 *  Copyright (C) 2024 Martin Fischer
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

#include <process.h>
#include <stdio.h>
#include <stdlib.h>

#include <Windows.h>
#include <fileapi.h>
#include <shlobj.h>
#include <Shlwapi.h>

#include <wlib.h>
#include "i18n.h"

#include <gtk/gtk.h>

#define itoa(a,b,c) _itoa(a,b,c)
#define getpid() _getpid()

extern char  wConfigName[];

// Each function has a buffer of its own, so a result stays valid when another
// of these functions is called

/**
 * Return the path to a temporary directory. The directory is not created.
 * The result is put into a buffer and is valid until the next call.
 *
 * \return pointer to fully qualified directory path
 */

char *
wGetTempPath()
{
	static char tempPath[MAX_PATH + 1];
	DWORD retChars;

	retChars = GetTempPath(sizeof(tempPath), tempPath);

	if (retChars == 0 || retChars >= sizeof(tempPath)) {
		// no temp directory, or the name doesn't fit: use the work directory
		g_strlcpy(tempPath, wGetAppWorkDir(), sizeof(tempPath));
		g_strlcat(tempPath, "\\", sizeof(tempPath));
	}
	g_snprintf(tempPath + strlen(tempPath), sizeof(tempPath) - strlen(tempPath),
	           "xtc%d", getpid());

	return(tempPath);
}

/**
 * Get the Windows version, eg. "Microsoft Windows [Version 10.0.26200.1234]"
 * like the ver command shows it. The result is put into a buffer and is valid
 * until the next call.
 *
 * RtlGetVersion() reports the true version, GetVersionEx() would report the
 * one in the manifest. Running ver in a pipe doesn't work reliably from a GUI
 * program.
 *
 * \return buffer containing the zero terminated string
 *
 */

char *
wGetOSVersion()
{
	typedef LONG(WINAPI * RtlGetVersion_t)(PRTL_OSVERSIONINFOW);
	static char osVersion[100];
	RTL_OSVERSIONINFOW info = { sizeof(info) };
	RtlGetVersion_t rtlGetVersion = NULL;
	HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	DWORD ubr = 0;
	DWORD size = sizeof(ubr);

	if (ntdll) {
		rtlGetVersion = (RtlGetVersion_t)(void (*)(void))GetProcAddress(ntdll,
		                "RtlGetVersion");
	}
	if (!rtlGetVersion || rtlGetVersion(&info) != 0) {
		g_strlcpy(osVersion, "Microsoft Windows (unknown version)",
		          sizeof(osVersion));
		return(osVersion);
	}

	// The update build revision, the last part of the version ver shows
	if (RegGetValueW(HKEY_LOCAL_MACHINE,
	                 L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR",
	                 RRF_RT_REG_DWORD, NULL, &ubr, &size) != ERROR_SUCCESS) {
		ubr = 0;
	}

	g_snprintf(osVersion, sizeof(osVersion),
	           "Microsoft Windows [Version %lu.%lu.%lu.%lu]",
	           info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber, ubr);

	return(osVersion);
}

/**
 * Get the name of the configuration file.
 *
 * \return pointer to the filename.
 *
 */

char *
wGetProfileFilename()
{
	static char profileName[MAX_PATH + 1];

	g_snprintf(profileName, sizeof(profileName), "%s\\%s.ini", wGetAppWorkDir(),
	           wConfigName);

	return(profileName);
}

/**
 * Get the name of the current user. The result is put into a buffer and is
 * valid until the next call.
 *
 * \return buffer containing the zero terminated string, empty if unknown
 *
 */

char *
wGetUserID()
{
	static char userID[256 + 1];		// UNLEN + 1
	DWORD bufferSize = sizeof(userID);

	if (!GetUserName(userID, &bufferSize)) {
		userID[0] = '\0';
	}

	return(userID);
}

/** Get the user's profile directory. Other than on UNIX Windows differentiates
 * between the home directory and and the profile directory.
 *
 * \return    pointer to the user's profile directory
 */

const char* wGetUserHomeRootDir(void)
{
	static char profileDir[MAX_PATH + 1];

	if (SHGetSpecialFolderPath(NULL, profileDir, CSIDL_PROFILE, 0) == 0) {
		wNoticeWithIcon(NT_ERROR, _("Cannot get user's profile directory"),
		                _("Exit"), NULL);
		wExit(0);
		return(NULL);
	} else {
		return(profileDir);
	}
}

const char *
wGetPlatformVersion(void)
{
	static char platformVersion[40];

	g_snprintf(platformVersion, sizeof(platformVersion), "GTK %d.%d.%d",
	           gtk_get_major_version(), gtk_get_minor_version(),
	           gtk_get_micro_version());

	return(platformVersion);
}
