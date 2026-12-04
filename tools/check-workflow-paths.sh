#!/bin/sh
# Check that the app workflows trigger on the same paths.
#
# ci-gtk3.yml, ci-gtk3-preview.yml, ci-windows-msvc.yml, codeql.yml and
# release.yml each list the app's paths under on: push and on: pull_request
# (release.yml: push only). The lists are kept by hand, so this fails when
# any of them differs from ci-gtk3.yml's push list, or a workflow has none.
#
# release.yml's list is the same without the guide exclusions below: the
# others leave the developer guide and the Markdown files to docs.yml, but
# release.yml redeploys the guide to GitHub Pages, so a guide-only push to
# main still runs it (Development Issues #115).
#
# usage: tools/check-workflow-paths.sh   (from the repository root)

dir=.github/workflows
files="ci-gtk3 ci-gtk3-preview ci-windows-msvc codeql release"

# Each paths: block of a workflow's on: section, one block per line.
blocks() {
	tr -d '\r' < "$1" | awk '
		/^on:/ { on = 1; next }
		on && /^[^ #]/ { exit }
		on && /^    paths:/ { inblock = 1; cur = ""; next }
		inblock && /^      - / { sub(/^      - /, ""); cur = cur " " $0; next }
		inblock { print cur; inblock = 0 }
		END { if (inblock) print cur }
	'
}

expected=$(blocks "$dir/ci-gtk3.yml" | head -n 1)
if [ -z "$expected" ]; then
	echo "FAIL: $dir/ci-gtk3.yml has no paths: list under on:"
	exit 1
fi
# The guide exclusions, last in ci-gtk3.yml's list. building.md comes back in:
# regression-windows runs the MSYS2 pacman line in its Windows section.
guide=" '!docs/doxygen/**' '!docs/*.md' '!docs/*.docx' '!*.md' 'docs/doxygen/building.md'"
case "$expected" in
*"$guide") ;;
*)
	echo "FAIL: $dir/ci-gtk3.yml's paths: don't end with the guide exclusions:$guide"
	exit 1
	;;
esac
expected_release=${expected%"$guide"}

status=0
for f in $files; do
	path="$dir/$f.yml"
	want=$expected
	[ "$f" = release ] && want=$expected_release
	found=$(blocks "$path")
	if [ -z "$found" ]; then
		echo "FAIL: $path has no paths: list under on:"
		status=1
		continue
	fi
	echo "$found" | while IFS= read -r block; do
		if [ "$block" != "$want" ]; then
			echo "FAIL: $path lists paths:$block"
			echo "      expected:$want"
			exit 1
		fi
	done || status=1
done
[ $status -eq 0 ] && echo "OK: the app workflows list the same paths:$expected (release.yml: without the guide exclusions)"
exit $status
