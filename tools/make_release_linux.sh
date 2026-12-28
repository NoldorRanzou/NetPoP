#!/bin/bash
# NetPoP: builds the game for Linux and packs it into release/NetPoP-<version>-linux-x86_64.tar.gz, and only the
# dedicated server into release/NetPoP-Server-<version>-linux-x86_64.tar.gz.
# .github/workflows/linux.yml runs it in Ubuntu 20.04, so that the programs work there and in anything newer.
# SDL, SDL_image and ENet go inside the programs. SDL opens the libraries of the desktop and the sound by itself,
# if there are any: a server doesn't need them.
set -e
cd "$(dirname "$0")/.."
root=$PWD
version=$(sed -n 's/^#define NETPOP_VERSION "\([0-9.]*\)"$/\1/p' src/config.h)
[ -n "$version" ] || { echo "NETPOP_VERSION not found in src/config.h" >&2; exit 1; }
libs=${NETPOP_LIBS:-$root/build/libs}
sources=$libs/sources

get() { # name, address, tag, commit
	[ -d "$sources/$1" ] || git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "$2" "$sources/$1"
	[ "$(git -C "$sources/$1" rev-parse HEAD)" = "$4" ] || { echo "$1 $3 is not the expected one" >&2; exit 1; }
}
compile() { # name, options of cmake
	cmake -S "$sources/$1" -B "$libs/build-$1" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$libs" -DCMAKE_PREFIX_PATH="$libs" -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF "${@:2}" > "$libs/$1.log"
	cmake --build "$libs/build-$1" -j"$(nproc)" >> "$libs/$1.log"
	cmake --install "$libs/build-$1" >> "$libs/$1.log"
}
if [ ! -f "$libs/ready" ]; then
	mkdir -p "$sources"
	get SDL https://github.com/libsdl-org/SDL release-2.32.8 98d1f3a45aae568ccd6ed5fec179330f47d4d356
	get SDL_image https://github.com/libsdl-org/SDL_image release-2.8.8 c1bf2245b0ba63a25afe2f8574d305feca25af77
	get enet https://github.com/lsalzman/enet v1.3.18 2662c0de09e36f2a2030ccc2c528a3e4c9e8138a
	compile SDL -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
	compile SDL_image -DSDL2IMAGE_BACKEND_STB=ON -DSDL2IMAGE_SAMPLES=OFF -DSDL2IMAGE_AVIF=OFF -DSDL2IMAGE_JXL=OFF -DSDL2IMAGE_TIF=OFF -DSDL2IMAGE_WEBP=OFF
	compile enet
	touch "$libs/ready"
fi

export PKG_CONFIG_PATH=$libs/lib/pkgconfig
flags=$(pkg-config --cflags sdl2 SDL2_image)
# In this order. The rest are parts of the C library.
all_libs="$libs/lib/libSDL2_image.a $libs/lib/libSDL2.a $libs/lib/static/libenet.a -lm -ldl -lpthread -lrt"
make -C src clean > /dev/null
make -C src -j"$(nproc)" CPPFLAGS="-Wall -D_GNU_SOURCE=1 $NETPOP_FLAGS" CFLAGS="-std=c99 -O2 $flags -I$libs/include" LIBS="$all_libs" MASTER_LIBS="$libs/lib/static/libenet.a"

name=NetPoP-$version-linux-x86_64
server_name=NetPoP-Server-$version-linux-x86_64
out=release/$name
server_out=release/$server_name
rm -rf "$out" "$server_out" "$out.tar.gz" "$server_out.tar.gz"
mkdir -p "$out/licenses" "$out/mods" "$out/replays"
cp NetPoP NetPoP-Server NetPoP-Master NetPoP.ini "$out/"
strip "$out/NetPoP" "$out/NetPoP-Server" "$out/NetPoP-Master"
cp -r data levels "$out/"
cp mods/mods.txt "$out/mods/"
cp replays/replays.txt "$out/replays/"
cp COPYING "$out/licenses/NetPoP-GPL3.txt"
cp doc/license_enet.txt "$out/licenses/enet.txt"
cp "$sources/SDL/LICENSE.txt" "$out/licenses/SDL2.txt"
cp "$sources/SDL_image/LICENSE.txt" "$out/licenses/SDL2_image.txt"
# The license (GPL) asks us to give the source code of exactly this program.
git archive --format=tar --prefix=NetPoP-source/ HEAD | xz -9e > "$out/source.tar.xz"
cp -r "$out" "$server_out"
rm -r "$server_out/NetPoP" "$server_out/replays" "$server_out/mods"
commit=$(git rev-parse --short HEAD)
for package in "$name:release_readme" "$server_name:server_readme"; do
	folder=release/${package%%:*}
	sed 's/\r$//' "doc/${package##*:}.txt" | sed -f tools/readme_linux.sed | sed "s/@VERSION@/$version ($commit)/" > "$folder/README.txt"
	if grep -v "Windows and Linux" "$folder/README.txt" | grep -n 'Windows\|\.exe\|Notepad\|\\'; then
		echo "$folder/README.txt still talks about Windows: change tools/readme_linux.sed" >&2
		exit 1
	fi
	chmod -R u=rwX,go=rX "$folder"
	chmod 755 "$folder"/NetPoP-Server "$folder"/NetPoP-Master
	tar -C release --owner=0 --group=0 --numeric-owner -c "${package%%:*}" | gzip -9 > "$folder.tar.gz"
	echo "$folder.tar.gz"
done
