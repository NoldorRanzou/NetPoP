NetPoP - Dedicated server
Version @VERSION@

NetPoP is Prince of Persia with online multiplayer: race, co-op and deathmatch.
This package is only for whoever wants to have a room always open, usually on a rented
computer (VPS). To play, download the other one, NetPoP-<version>-win64.zip.
It needs 64-bit Windows 10 or 11, or Windows Server 2019 or later.


HOW TO START IT
---------------
1. Extract the whole folder. Don't run it from inside the .zip.
2. Open UDP port 27015 in the firewall and, if there is one, in the router.
3. Open a command window in the folder, and write for example:

    NetPoP-Server.exe -dedicated 27015 -mode deathmatch -room "My server"

The room appears by itself in the list of rooms of the game (F2). It starts the matches
when there are players. The window shows who comes and goes, the kills, the results and
the chat, with the time.

It creates the file netpop.cfg, next to the program. Change it with Notepad, and open the
server again:

    updates = on              look for new versions and install them
    votes = on                the players can vote with commands in the chat
    demos = on                the players may record the matches
    maps = arena1, arena2     the cycle of maps of deathmatch, from the folder "levels"

To add your own maps, copy the .dat files to the folder "levels". The players get them by
themselves.


COMMANDS OF THE WINDOW
----------------------
Write them in the window of the server and press ENTER:

help                      all the commands
players                   who is in the room
updates on                turn the automatic updates on
updates off               turn them off
updates                   are they on? Is there a new version?
say <text>                write in the chat
map <name>  next          choose the next map, go to it now
kick <name>  ban <name>   throw a player out, or don't let them come back
unban <address>  bans     let them come back, see the list
votes on|off              allow votes
quit                      close the server


AUTOMATIC UPDATES
-----------------
They are on unless you turn them off. The server asks GitHub for the newest version when
it starts, and then every 6 hours. It downloads it in the background, waits until nobody
has been in the room for 30 seconds, installs it and opens the room again, with the same
options and in the same window. Nobody is thrown out.

netpop.cfg, NetPoP.ini, bans.txt and your own maps stay as they are. If you change a map
that comes with NetPoP, save it with another name.

There are two processes with the name NetPoP-Server.exe: one has the room, and the other
one starts it again after an update. If you close the first one, both close. If a program
or a task keeps your server open, it doesn't notice the updates.

To turn them off, use the command "updates off", which is remembered, or write
"updates = off" in netpop.cfg, or start the server with -update 0.


OPTIONS
-------
-dedicated <port>         UDP port of the room
-room <name>              name of the room
-mode race|coop|deathmatch
-teams 0|1                red against blue (deathmatch)
-minplayers 1 to 8        players needed to start
-map <name>               deathmatch: a map of the folder "levels". Write it several times to
                          play one after the other. "-map all" plays all of them
-arena 1|2                the big or the small arena, without -map
-levelset <file>          other levels
-public 0|1               show the room in the lists (1)
-master <address:port>    another server for the list of rooms, or "off"
-update 0|1               automatic updates (1)
-demos 0|1                the players may record the matches (1)
-votes 0|1                votes in the chat (1)
-maxplayers 2 to 8        how many can play, up to 4 in co-op. The next ones watch (8)
-allowspec 0|1            allow people to watch (1)
-maxspec 0 to 4           how many (4)
-video 1  -audio 1        show the match, following the players (for streaming)

Rules of deathmatch, with the usual value in brackets:
-kills 0 to 99            kills to win, 0 = no limit (10)
-minutes 0 to 60          longest match, 0 = no limit (10)
-potions all|original|healing|none
-potiontime 0 to 300      seconds until a potion comes back, 0 = never (20)
-health 1 to 10           lives (3)
-respawn 1 to 30          seconds until you come back (3)
-shield 0 to 10           seconds of protection when you come back (2)
-suicide 0|1              dying alone costs a point (1)
-unarmed 0|1              a hit kills whoever has the sword put away (0)


LIST OF ROOMS
-------------
NetPoP-Master.exe is the list of rooms. You only need it to have your own list instead of
the usual one. It uses UDP port 27100:

    NetPoP-Master.exe -port 27100

It doesn't update by itself while it is alone. The updates of a server in the same folder
replace it, and it uses the new version the next time that it is opened.


CREDITS AND LICENSE
-------------------
Prince of Persia was created by Jordan Mechner and published by Broderbund.
NetPoP is based on SDLPoP, by NagyD and others: https://github.com/NagyD/SDLPoP
It is free software under the GNU GPL, version 3 or later, without any warranty.
The source code is in source.tar.xz, and the licenses in the folder "licenses".
This is an unofficial fan project.
