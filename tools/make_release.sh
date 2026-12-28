#!/bin/bash
# NetPoP: builds the game and packs everything needed to play into release/NetPoP-<version>-win64.zip,
# and everything needed for a dedicated server into release/NetPoP-Server-<version>-win64.zip.
# Run it from the MSYS2 UCRT64 terminal: tools/make_release.sh
# The version is NETPOP_VERSION, in src/config.h. For the games to update by themselves, publish both .zip on
# GitHub as a release with the tag v<version>, without changing the names of the files.
set -e
cd "$(dirname "$0")/.."
BIN=/ucrt64/bin
version=$(sed -n 's/^#define NETPOP_VERSION "\([0-9.]*\)"$/\1/p' src/config.h)
[ -n "$version" ] || { echo "NETPOP_VERSION not found in src/config.h" >&2; exit 1; }
name=NetPoP-$version-win64
out=release/$name
server_name=NetPoP-Server-$version-win64
server_out=release/$server_name

# The license (GPL) asks us to give the source code of exactly this program.
if ! git diff --quiet HEAD; then
	echo "There are changes without a commit: commit them first." >&2
	exit 1
fi
make -C src -j4 >/dev/null

rm -rf "$out" "$out.zip" "$server_out" "$server_out.zip"
mkdir -p "$out/licenses" "$out/mods" "$out/replays"
cp NetPoP.exe NetPoP-Server.exe NetPoP-Master.exe NetPoP.ini "$out/"
strip "$out"/*.exe
cp -r data levels nukemnet "$out/"
cp mods/mods.txt "$out/mods/"
cp replays/replays.txt "$out/replays/"
sed "s/@VERSION@/$version ($(git rev-parse --short HEAD))/" doc/release_readme.txt | sed 's/\r$//; s/$/\r/' > "$out/README.txt"
cp COPYING "$out/licenses/NetPoP-GPL3.txt"
# .tar.xz and not .zip, because it takes half the space. Windows 11 opens it.
git archive --format=tar --prefix=NetPoP-source/ HEAD | xz -9e > "$out/source.tar.xz"

# Every .dll of MSYS2 that the programs need, and the ones that those need.
# SDL2.dll loads SDL3.dll by itself, so nothing mentions it.
pending=("$out"/*.exe "$BIN/SDL3.dll")
cp "$BIN/SDL3.dll" "$out/"
while [ ${#pending[@]} -gt 0 ]; do
	file=${pending[0]}
	pending=("${pending[@]:1}")
	for dll in $(objdump -p "$file" | sed -n 's/^\s*DLL Name: //p'); do
		if [ -f "$BIN/$dll" ] && [ ! -f "$out/$dll" ]; then
			cp "$BIN/$dll" "$out/"
			pending+=("$BIN/$dll")
		fi
	done
done

# Their licenses. Some packages have several files with the same name, in different folders.
for package in $(for dll in "$out"/*.dll; do pacman -Qqo "$BIN/$(basename "$dll")"; done | sort -u); do
	short=${package#mingw-w64-ucrt-x86_64-}
	if [ "$short" = enet ]; then # its package doesn't bring any
		cp doc/license_enet.txt "$out/licenses/enet.txt"
		continue
	fi
	files=$(pacman -Qql "$package" | grep '/share/licenses/.*[^/]$') || { echo "No license found for $package" >&2; exit 1; }
	for file in $files; do
		relative=${file#*/share/licenses/}
		cp "$file" "$out/licenses/${relative//\//-}"
	done
done

# The server is the same without what is only for playing. The updates know the package by the absence of NetPoP.exe.
cp -r "$out" "$server_out"
rm -r "$server_out/NetPoP.exe" "$server_out/nukemnet" "$server_out/replays" "$server_out/mods"
sed "s/@VERSION@/$version ($(git rev-parse --short HEAD))/" doc/server_readme.txt | sed 's/\r$//; s/$/\r/' > "$server_out/README.txt"

for package in "$name" "$server_name"; do
	(cd release && /c/Windows/System32/tar.exe -a --options zip:compression-level=9 -cf "$package.zip" "$package") &
done
wait
for package in "$name" "$server_name"; do
	[ -s "release/$package.zip" ] || { echo "Could not make release/$package.zip" >&2; exit 1; }
	echo "release/$package.zip"
done
