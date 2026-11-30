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

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <wlib.h>
#include "../gtkint.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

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
	static char tempPath[PATH_MAX];

	g_snprintf(tempPath, sizeof(tempPath), "%s/xtc%d", g_get_tmp_dir(),
	           (int)getpid());

	return(tempPath);
}

/**
 * Get the operating system version, eg. "Fedora Linux 44 (Linux 7.0.10)".
 * The distribution's name is taken from os-release where there is one, the
 * kernel from uname(). The result is put into a buffer and is valid until the
 * next call.
 *
 * \return buffer containing the zero terminated string
 *
 */

char *
wGetOSVersion()
{
	static char osVersion[256];
	struct utsname name;
	gchar *pretty = NULL;

	// cppcheck runs without the GLib headers, so it can't evaluate this
	// cppcheck-suppress syntaxError
#if GLIB_CHECK_VERSION(2, 64, 0)
	pretty = g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
#endif

	if (uname(&name) != 0) {
		g_strlcpy(osVersion, pretty ? pretty : "Unknown operating system",
		          sizeof(osVersion));
	} else if (pretty) {
		g_snprintf(osVersion, sizeof(osVersion), "%s (%s %s)", pretty,
		           name.sysname, name.release);
	} else {
		g_snprintf(osVersion, sizeof(osVersion), "%s %s", name.sysname,
		           name.release);
	}
	g_free(pretty);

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
	static char profileName[PATH_MAX];

	g_snprintf(profileName, sizeof(profileName), "%s/%s.ini",
	           wGetAppWorkDir(), wConfigName);

	return(profileName);
}

/**
 * Get the name of the current user. The result is put into a buffer and is
 * valid until the next call.
 *
 * \return buffer containing the zero terminated string
 *
 */

char *
wGetUserID()
{
	static char userID[256];

	g_strlcpy(userID, g_get_user_name(), sizeof(userID));

	return(userID);
}

/** Get the user's profile directory. Other than on UNIX Windows differentiates
 * between the home directory and and the profile directory.
 *
 * \return    pointer to the user's profile directory
 */

const char* wGetUserHomeRootDir(void)
{
	return(wGetUserHomeDir());
}

const char* wGetPlatformVersion()
{
	static char platformVersion[40];

	g_snprintf(platformVersion, sizeof(platformVersion), "GTK %u.%u.%u",
	           gtk_get_major_version(), gtk_get_minor_version(),
	           gtk_get_micro_version());

	return(platformVersion);
}
