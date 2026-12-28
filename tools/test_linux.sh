#!/bin/bash
# NetPoP: tests the packages of tools/make_release_linux.sh on a computer without a screen (it needs xvfb, xdotool,
# imagemagick and python3).  Usage: tools/test_linux.sh <folder with the .tar.gz files> <test packages of an update> <results>
packages=$(realpath "$1"); updates=$(realpath "$2"); mkdir -p "$3"; results=$(realpath "$3")
work=$(mktemp -d); failed=0
check() { if eval "$2"; then echo "ok      $1"; else echo "FAILED  $1"; failed=1; fi; }
wait_for() { # file, text, seconds
	for ((i = 0; i < $3 * 5; ++i)); do grep -q -- "$2" "$1" 2>/dev/null && return 0; sleep 0.2; done; return 1
}
export DISPLAY=:77 SDL_AUDIODRIVER=dummy
Xvfb :77 -screen 0 1400x900x24 > /dev/null 2>&1 & xvfb=$!
sleep 2
mkdir "$work/game" "$work/server"
tar -C "$work/game" -xzf "$packages"/NetPoP-[0-9]*.tar.gz; tar -C "$work/server" -xzf "$packages"/NetPoP-Server-*.tar.gz
game=$(echo "$work"/game/*); server=$(echo "$work"/server/*)
check "the packages have the programs" '[ -x "$game/NetPoP" ] && [ -x "$server/NetPoP-Server" ] && [ -x "$server/NetPoP-Master" ] && [ ! -e "$server/NetPoP" ]'
check "no library is missing" '! ldd "$game/NetPoP" "$game/NetPoP-Server" "$game/NetPoP-Master" | grep "not found"'

# ---- A room with two players, and the list of rooms ----
"$server/NetPoP-Master" -port 27990 > "$results/master.txt" 2>&1 & master=$!
printf 'master = 127.0.0.1:27990\nupdates = off\n' | tee "$game/netpop.cfg" > "$server/netpop.cfg"
mkfifo "$work/console"
(cd / && exec "$server/NetPoP-Server" -dedicated 27015 -mode deathmatch -room Linux < "$work/console" > "$results/server.txt" 2>&1) & room=$!
exec 7> "$work/console"
check "the server opens the room" 'wait_for "$results/server.txt" "Write help" 20'
check "the list of rooms shows it" 'wait_for "$results/master.txt" "Linux" 20'
for name in Ana Beto; do
	(cd / && exec "$game/NetPoP" -connect 127.0.0.1:27015 -name $name > "$results/$name.txt" 2>&1) & eval "$name=$!"
	sleep 1
done
check "Ana enters" 'wait_for "$results/server.txt" "Ana" 20'
check "Beto enters" 'wait_for "$results/server.txt" "Beto" 20'
sleep 25
echo "say hello" >&7; echo help >&7; echo updates >&7; sleep 3
i=0; for window in $(xdotool search --name "Prince|NetPoP"); do import -window "$window" "$results/window$((i++)).png"; done
check "two windows" '[ $i -ge 2 ]'
check "the console answers" 'grep -qi "updates" "$results/server.txt"'
check "both players are still there" 'kill -0 $Ana && kill -0 $Beto && kill -0 $room'
check "replays are recorded" 'ls "$game"/replays/*/*.npd "$game"/replays/*.npd 2>/dev/null | grep -q npd'
kill $Ana $Beto; sleep 2
echo quit >&7; sleep 3
check "quit closes the server" '! kill -0 $room 2>/dev/null'; wait $room; echo "        exit code $?"
exec 7>&-

# The title screen, alone.
(cd / && exec "$game/NetPoP" > "$results/title.txt" 2>&1) & title=$!
sleep 12; import -window root "$results/title.png"
check "the game starts alone" 'kill -0 $title'; kill $title; sleep 1
(cd / && exec "$server/NetPoP-Server" -dedicated 27016 -master off < /dev/null > "$results/stop.txt" 2>&1) & stopped=$!
wait_for "$results/stop.txt" "Write help" 20; sleep 2; kill -TERM $stopped; sleep 3
check "SIGTERM (systemd) closes the server" '! kill -0 $stopped 2>/dev/null'

# ---- An update, from a page of this computer instead of GitHub ----
web=$work/web; mkdir -p "$web/download/v9.9" "$work/up"
cp "$updates"/*-9.9-*.tar.gz "$web/download/v9.9/"
python3 - "$web" <<'PY'
import hashlib, json, os, sys
folder = sys.argv[1] + "/download/v9.9/"
assets = [{"name": n, "size": os.path.getsize(folder + n), "digest": "sha256:" + hashlib.sha256(open(folder + n, "rb").read()).hexdigest()} for n in sorted(os.listdir(folder))]
json.dump({"tag_name": "v9.9", "assets": assets}, open(sys.argv[1] + "/latest", "w"))
PY
python3 -m http.server 27991 --bind 127.0.0.1 --directory "$web" > /dev/null 2>&1 & http=$!
for f in "$updates"/*.tar.gz; do case $f in *-9.9-*) ;; *) tar -C "$work/up" -xzf "$f";; esac; done
up=$(echo "$work"/up/NetPoP-Server-*); up_game=$(echo "$work"/up/NetPoP-[0-9]*)
printf '# mine\nroom = Kept\nmaster = off\n' > "$up/netpop.cfg"; echo mine > "$up/levels/mine.txt"
mkfifo "$work/console2"
(cd / && exec "$up/NetPoP-Server" -dedicated 27017 -mode deathmatch < "$work/console2" > "$results/update.txt" 2>&1) & updated=$!
exec 8> "$work/console2"
wait_for "$results/update.txt" "Write help" 20
(cd / && exec "$game/NetPoP" -connect 127.0.0.1:27017 -name Carla > "$results/Carla.txt" 2>&1) & Carla=$!
wait_for "$results/update.txt" "will be installed" 40; sleep 8
check "it waits while somebody is in the room" '! grep -q "was installed" "$results/update.txt" && grep -q Carla "$results/update.txt"'
kill $Carla
check "it installs the update when the room is empty" 'wait_for "$results/update.txt" "9.9 was installed" 40'
sleep 6
check "the same process goes on with the new version" 'kill -0 $updated && [ "$(grep -c "Write help" "$results/update.txt")" = 2 ]'
check "the console works after the update" 'echo "updates off" >&8; sleep 2; grep -q "updates" "$up/netpop.cfg"'
check "the files of the owner are kept" 'grep -q "room = Kept" "$up/netpop.cfg" && [ -e "$up/levels/mine.txt" ]'
echo quit >&8; sleep 3; check "it closes" '! kill -0 $updated 2>/dev/null'; exec 8>&-
(cd / && exec "$up_game/NetPoP" > "$results/update_game.txt" 2>&1) & updated=$!
check "the game updates itself" 'wait_for "$results/update_game.txt" "9.9 was installed" 40'
sleep 6; check "and it opens again" 'kill -0 $updated && [ "$(readlink /proc/$updated/exe)" = "$up_game/NetPoP" ]'
import -window root "$results/updated.png"; kill $updated
# A download that was changed must not be used.
rm -rf "$work/up"; mkdir "$work/up"; for f in "$updates"/NetPoP-Server-[0-8]*.tar.gz; do tar -C "$work/up" -xzf "$f"; done
printf x | dd of="$(ls "$web"/download/v9.9/NetPoP-Server-*)" bs=1 seek=5000 conv=notrunc 2>/dev/null
(cd / && exec "$up/NetPoP-Server" -dedicated 27018 -master off < /dev/null > "$results/bad.txt" 2>&1) & bad=$!
check "a wrong download is rejected" 'wait_for "$results/bad.txt" "not correct" 40 && ! grep -q "was installed" "$results/bad.txt"'
kill $bad $http $master $xvfb
exit $failed
