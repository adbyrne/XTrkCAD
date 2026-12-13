# CMakeList for the LIB directory
#
# Include the subdirectories for params, examples and params
# Generate and install a Readme.txt file from markdown if pandoc is available on the system
# install desktop integration following freedesktop.org specification
#
project(lib C)

add_subdirectory(params)

install(FILES
	COPYING
	xtrkcad.xtq
	xtrkcad.upd
	DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
	)

# install parameter files
install(DIRECTORY params
		DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
		FILES_MATCHING
		PATTERN "*.xtp")

# install demos
install(DIRECTORY demos
		DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
		FILES_MATCHING
		PATTERN "*.xtr")

# install example layouts, and README.txt, which describes them
install(DIRECTORY examples
		DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
		FILES_MATCHING
		PATTERN "*.xtc"
		PATTERN "README.txt")

# README.txt and the User Guide's "Example layouts" page (app/doc/examples.dox)
# both have to list every example layout, and no example that is gone
# (Development Issues #129)
if(XTRKCAD_TESTING)
	find_package(Python3 QUIET COMPONENTS Interpreter)
	if(Python3_FOUND)
		add_test(NAME ExamplesListedSelfTest
			COMMAND ${Python3_EXECUTABLE}
				${CMAKE_SOURCE_DIR}/tools/check-examples-listed.py --self-test)
		add_test(NAME ExamplesListed
			COMMAND ${Python3_EXECUTABLE}
				${CMAKE_SOURCE_DIR}/tools/check-examples-listed.py ${CMAKE_SOURCE_DIR})
	else()
		message(STATUS "Python3 not found -- ExamplesListed ctest will not be registered")
	endif()
endif()

# install release documentation Readme and CHANGELOG
# depends on pandoc
#
set( infile "${CMAKE_CURRENT_SOURCE_DIR}/Readme.md" )
set( outfile "${CMAKE_CURRENT_BINARY_DIR}/Readme.txt" )
set( changelogin "${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md" )
set( changelogout "${CMAKE_CURRENT_BINARY_DIR}/CHANGELOG.txt" )

if(PANDOC_FOUND)
	add_custom_command(OUTPUT "${outfile}"
					   COMMAND ${PANDOC_EXECUTABLE} "--from=Markdown" "--to=plain" "-o" ${outfile} ${infile}
					   DEPENDS "${infile}"
					  )
	add_custom_target(CHANGELOG ALL DEPENDS ${changelogout})
	add_custom_command(OUTPUT "${changelogout}"
					   COMMAND ${PANDOC_EXECUTABLE} "--from=Markdown" "--to=plain" "-o" ${changelogout} ${changelogin}
					   DEPENDS "${changelogin}"
					  )
	add_custom_target(Readme ALL DEPENDS ${outfile})
	install(FILES ${outfile} ${changelogout}
			DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
			)
else()
	message(STATUS "Pandoc is not available on this system, Readme.txt and CHANGELOG.txt are not generated!")
endif()

if(UNIX AND NOT APPLE)
	configure_file(${CMAKE_CURRENT_SOURCE_DIR}/xtrkcad-setup.in ${CMAKE_CURRENT_BINARY_DIR}/xtrkcad-setup @ONLY)
	install(PROGRAMS
		${CMAKE_CURRENT_BINARY_DIR}/xtrkcad-setup
		DESTINATION ${XTRKCAD_SHARE_INSTALL_DIR}
		)
	install(FILES
		xtrkcad.png
		DESTINATION "${XTRKCAD_SHARE_INSTALL_DIR}/pixmaps"
		RENAME "${XTRKCAD_BIN}.png"
		)
	if (XTRKCAD_BUILD_FLATPAK)
		set(_flatpak_id "${XTRKCAD_FLATPAK_DOMAIN}.${XTRKCAD_BIN}")
		install(FILES
			xtrkcad.flatpak.desktop
			DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
			RENAME ${_flatpak_id}.desktop
			)
		install(FILES
			xtrkcad.xml
			DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages"
			RENAME ${_flatpak_id}.xml
			)
		install(FILES
			xtrkcad.metainfo.xml
			DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo"
			RENAME ${_flatpak_id}.metainfo.xml
			)
		install(FILES
			xtrkcad_logo_128x128.svg
			DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
			RENAME ${_flatpak_id}.svg
			)
	else()
		configure_file(${CMAKE_CURRENT_SOURCE_DIR}/xtrkcad.desktop.in ${CMAKE_CURRENT_BINARY_DIR}/${XTRKCAD_BIN}.desktop @ONLY)
		install(FILES
			${CMAKE_CURRENT_BINARY_DIR}/${XTRKCAD_BIN}.desktop
			DESTINATION "${XTRKCAD_SHARE_INSTALL_DIR}/applications"
			)
		install(FILES
			xtrkcad.xml
			DESTINATION "${XTRKCAD_SHARE_INSTALL_DIR}/applications"
			)
		# System-wide menu entry, icon and file type. The distribution's
		# triggers (desktop-file-utils, shared-mime-info, the icon cache)
		# register them for every user. Each file is named after this
		# build's binary, so several versions can be installed side by side.
		install(FILES
			${CMAKE_CURRENT_BINARY_DIR}/${XTRKCAD_BIN}.desktop
			DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
			)
		install(FILES
			xtrkcad.xml
			DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages"
			RENAME ${XTRKCAD_BIN}.xml
			)
		install(FILES
			xtrkcad_logo_128x128.svg
			DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
			RENAME ${XTRKCAD_BIN}.svg
			)
		install(FILES
			xtrkcad.png
			DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/64x64/apps"
			RENAME ${XTRKCAD_BIN}.png
			)
	endif()
endif()
