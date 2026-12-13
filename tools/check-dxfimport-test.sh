#!/bin/sh
# Check the XTI file XTrackCAD's -Tdxfimport: test wrote (LayoutDxfImportTest(),
# dxfimport.c; Development Issues #127): count each kind of segment the DXF
# import made, and compare with what the DXF file holds.
#
# Usage: tools/check-dxfimport-test.sh <file.xti> <expected>
#
# <expected> lists the counts in this order, e.g. "L3=1 A3=2 G3=0 Y4=1 F4=0
# vertices=25 colored=0": lines, arcs (a circle is a 360 degree arc), filled
# circles, polygons and polylines, filled polygons, all their vertices, and
# the segments with a colour other than black. A DXF circle or closed polyline
# is an outline, so the import must not make G3 or F4. An object without a
# colour of its own takes its layer's, so "colored" shows the LAYER table was
# read.

XTI=$1
EXPECTED=$2

if [ ! -s "$XTI" ]; then
	echo "FAIL: no XTI file $XTI"
	exit 1
fi

# Each segment line starts with a tab; a polygon's vertices follow its Y4/F4
# line, two tabs in. Line endings are LF, the import writes them itself.
GOT=$(awk '
	/^\t[LAGYF][34] / { if ($2 != 0) c++ }
	/^\tL3 / { l++ }
	/^\tA3 / { a++ }
	/^\tG3 / { g++ }
	/^\tY4 / { y++; v += $4 }
	/^\tF4 / { f++; v += $4 }
	END { printf "L3=%d A3=%d G3=%d Y4=%d F4=%d vertices=%d colored=%d", l, a, g, y, f, v, c }
' "$XTI")

if [ "$GOT" != "$EXPECTED" ]; then
	echo "FAIL: $XTI"
	echo "  expected: $EXPECTED"
	echo "  got:      $GOT"
	exit 1
fi
echo "OK: $GOT"
