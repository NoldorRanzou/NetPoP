NetPoP - Prince of Persia with online multiplayer, by Noldor Ranzou
Based on SDLPoP, by David Nagy and others
Version @VERSION@, for 64-bit Windows 10 and 11

Everybody in a room should have the same version. Windows and Linux can play together.


START
-----
1. Extract the whole zip into a folder of your own, for example C:\Games\NetPoP.
   Don't run the game from inside the zip, and don't use "Program Files".
2. Open NetPoP.exe.
   If Windows shows "Windows protected your PC": this program isn't signed.
   Only go on if you trust whoever gave it to you: More info > Run anyway.
3. If Windows asks whether NetPoP can use the network, allow it on private networks.
4. Press any key to close the first screen. Then, on the title screen,
   press F2: that is the list of rooms.


PLAY ONLINE (F2)
----------------
N  your name                    T  your team: red, blue or auto
C  create a room                ENTER  play in the selected room
A  type the address of a room   W  watch the selected room
R  refresh the list             ESC  back

Rooms from the Internet and from your local network appear by themselves.
The list of the Internet comes from the server bdbros.ddns.net. The rooms you create
appear there too, with the address of your connection. To avoid it, use -public 0.

You can also press A and type the address of whoever created the room,
for example 203.0.113.9:27015.

To use another server for the list, or none, write one of these lines in the file
netpop.cfg, next to NetPoP.exe. You can create it with Notepad:

    master = 203.0.113.5:27100
    master = off

To create a room that people can enter from the Internet, your router must send
UDP port 27015 to your PC ("port forwarding").

Creating a room (C) shows all its options: mode, name, map, recording, players, spectators
and the rules of deathmatch. Up and down choose one, left and right change it, ENTER creates the room.

Then you are in the lobby, with the list of players. When everybody is in, the host presses
ENTER to start. More players can join later. The other keys of the lobby:

O  options of the next match, only for the host
T  chat                         N  your name
F7 change your team             L  leave the room

To go back there while playing: Esc > Back to the lobby. ENTER returns to the match. If you
are the host, the match ends for everybody, and the game asks first.


UPDATES
-------
When NetPoP starts, it asks GitHub for the newest version. If there is one, it is downloaded
in the background, installed when you are on the title screen and not in a room, and
the game opens again. Your name, settings and saved games stay as they are.

To turn it off: Esc while playing > Settings > General > Automatic updates. You can also
write "updates = off" in netpop.cfg, or start the game with -update 0.

If you change the levels of the folder "levels", save them with another name:
an update replaces the files that come with the game, except NetPoP.ini.

Dedicated servers update by themselves too. They look for a new version every 6 hours, and
install it when nobody has been in the room for 30 seconds. Then the room opens again in the
same window. To turn it off, write "updates off" in that window ("updates on" turns it on).


MODES
-----
Race             Up to 8 players. The first one to finish the 12 levels wins.
                 The players don't touch each other.
Co-op            Up to 4 players share the level: gates, buttons, guards and potions.
Deathmatch       Up to 8 players fight with swords. The first one to 10 kills wins.
Team Deathmatch  The same, red against blue. Teammates can't hurt each other.

Up to 4 more people can watch.


POTIONS OF DEATHMATCH
---------------------
Small red        one more hit point
Big red          one more place for hit points, and all of them full
Green            you fall slowly for a while
White            turns the screen of the others upside down
Yellow           strength: your next hit takes two points
Cyan             shield for 10 seconds: swords don't hurt you, and neither does poison
Magenta          shadow for 15 seconds: the others hardly see you, and their swords, the
                 spikes, the chompers and the loose floors go through you. Poison and
                 falls from high up still hurt or kill, also if you fall on spikes.
                 It ends when you strike with the sword
Blue             poison, or opens a gate


KEYS
----
Arrows           run, jump, climb, crouch
Shift            grab a ledge, pick up, drink, strike with the sword
Shift + arrows   careful steps
Up               with the sword: block
Down             with the sword: put it away
Space            time left
Esc              menu
Alt + Enter      full screen
Ctrl + A         start the level again; in deathmatch, give up

In a room, also while playing:
T                chat with everybody. ENTER sends it, ESC cancels it
Y                chat only with your team. Spectators chat with each other
F4               change your name
F7               change your team, in Team Deathmatch
F8               watch, or play again. While watching, Left and Right change the player
Tab              score, in deathmatch and in a race: places, levels, matches won and ping
                 (the delay with the host in milliseconds. The lower, the better)

The menu (Esc) stops the game for everybody in co-op, and only for you in a race.
In deathmatch nothing stops: you stay where you are, and the others can hurt you while
the menu is open.

In a room there are no cheats, quicksaves or fast forward. The fixes of the
original game (Settings > Gameplay) are those of whoever has created the room, and the
MODS settings are not used. Choose them before creating it: they are hidden in a room.


GAMEPAD
-------
The buttons have the names of an Xbox gamepad. With others, use the ones in the same place.

D-pad            run, jump, climb, crouch. The left stick only runs
Y                jump, climb; with the sword: block
A                crouch; with the sword: put it away
X, LT or RT      the same as Shift
Start            menu
Back             in a room, while you hold it: score, places and matches won

To change the buttons: Esc or Start > Settings > Controls, at the end of the list. Choose
an action, press A or Enter, and then the new button. If another action had it, they are
exchanged. There are also "jump left" and "jump right", which have no button at first.
The D-pad and the sticks always move the Prince, and Start always opens the menu.

On the title screen:
Back             list of rooms (F2)
Y                replays (F3)

In the lobby of a room:
A or Start       start the match, if you are the host, or go back to it
X                options of the next match, only for the host
LB               change your team, in Team Deathmatch
RB, Y            change your name, leave the room

In the lists, the D-pad or the left stick choose, A accepts, and B goes back. The buttons for
the rest are at the bottom of each screen. To write your name or an address: up and down
change the letter, right adds another one, and left deletes it.

Watching a match: left and right change the player, and Y is to play.
Watching a replay: up and down go forward or back, LB and RB change the speed, A stops it,
Y is the automatic camera, X hides the line at the top, and B goes back to the list.

The chat and the votes need the keyboard.


VOTES
-----
The players of a room can vote. Press T, write one of these and press ENTER:

!help                     show the commands
!yes  !no                 vote
!map                      show the maps, with their numbers (deathmatch)
!map arena2               the next match has this map. The number works too
!next                     end this match and go to the next one
!restart                  start the match or the race again
!kick Ana                 kick somebody out. They can't come back for 5 minutes
!players                  show the players, with their numbers
!kills 20  !minutes 5     change a rule from the next match. Also !potions, !potiontime,
                          !health, !respawn, !shield, !suicide and !unarmed (see OPTIONS)

A vote lasts 30 seconds, and passes when more than half of the players say yes. When the
time is up, it also passes with two or more yes, if there are fewer no; but not to kick.
Whoever creates the room doesn't need a vote: the same commands work at once. Also:

!ban Ana                  kick somebody out, and don't let their address in again.
!ban 203.0.113.9          The same, with the address
!unban 203.0.113.9        let this address in again
!bans                     show the banned addresses
!votes on, !votes off     allow votes or not

In the window of NetPoP-Server.exe, write them without the "!". There are two more there:
"say hello" writes in the chat, and "quit" closes the server.
The banned addresses are in bans.txt, next to the program. It can be changed with Notepad.
Some connections change their address from time to time, or share it with other people.


REPLAYS (F3)
------------
The matches of a room are recorded by the game of each player, in the folder "replays".
Press Ctrl + Tab while playing to stop recording, or to start again.
If you join a match in progress, your replay starts at that moment.
On the title screen, F3 shows the list: ENTER plays the selected one, and DEL, pressed twice,
deletes it. You can also drop a file .npd on NetPoP.exe.

While watching a replay of a room:
Down, Up         go back or forward 10 seconds
Page Down, Up    go back or forward 1 minute
Home             go back to the start
Space            stop and go on
F, S             faster (up to 8 times) and slower (down to a quarter)
Left, Right      see another player
C                automatic camera: it goes to the player with more action
H                hide or show the line with the name and the time
Tab              score, in deathmatch and in a race
Esc              back to the list

In deathmatch, the health of the nearest opponent is at the bottom right, as while playing.
You hear the player you are watching. The replays of previous versions have sound too.

Whoever creates the room decides if the matches can be recorded: with "Recording"
in the options of the room, in Settings > General > Record online matches, or with -demos 0 or 1.
A change counts from the next match. Dedicated servers don't record anything themselves.
Replays from versions that can't play together with yours are shown in gray: they don't work.

Playing alone, Ctrl + Tab starts and stops a replay of SDLPoP (.p1r). They are in the list too.


OPTIONS
-------
They are written after the name of the program, in a command window or a shortcut:

    NetPoP.exe -host 27015 -mode deathmatch -teams 1 -name Ana -team red
    NetPoP.exe -connect 203.0.113.9:27015 -name Beto -team blue

-host <port>              create a room
-connect <address:port>   enter a room
-name <name>              your name
-team red|blue|auto       your team
-spectate                 enter to watch
-rooms                    open the list of rooms at the start
-update 0|1               look for a new version at the start (1)
-master <address:port>    another server for the list of rooms, or "off"

For whoever creates the room:
-room <name>              name of the room
-mode race|coop|deathmatch
-teams 0|1                red against blue (deathmatch)
-levelset <file>          other levels. The players get them from the host.
-arena 1|2                arena of deathmatch without -levelset: 1 = big, up to 8 players,
                          2 = small, for 2 to 4. They are levels\arena1.dat and arena2.dat
-map <name>               deathmatch: a map of the folder "levels", like arena1, or another
                          file. Write it several times to play one after the other:
                          -map arena1 -map arena2. "-map all" plays all those of the folder
-public 0|1               show the room in the lists (1)
-demos 0|1                the players may record the matches (1)
-votes 0|1                the players can vote with commands in the chat (1)
-maxplayers 2 to 8        how many can play, up to 4 in co-op. The next ones watch (8)
-allowspec 0|1            allow people to watch (1)
-maxspec 0 to 4           how many (4)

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


SERVERS
-------
NetPoP-Server.exe runs a room without playing. It starts the matches by itself.
Its window shows who comes and goes, the kills, the results and the chat, with the time:

    NetPoP-Server.exe -dedicated 27015 -mode deathmatch -room "My server"

-minplayers 1 to 8        players needed to start
-video 1  -audio 1        show the match, following the players (for streaming)

The first time, it creates netpop.cfg, next to the program, with these lines among others.
Change them with Notepad, and open the server again:

    maps = arena1, arena2
    votes = on

"maps" is the cycle of maps of deathmatch, from the folder "levels". The map changes after
each match, and the players get it by themselves. To add your own, copy the .dat file there.

NetPoP-Master.exe is the list of rooms. Only one person needs to run it, on a server
with a public address. It uses UDP port 27100, which must be open in the firewall:

    NetPoP-Master.exe -port 27100


NUKEMNET
--------
Copy nukemnet\netpop.js into the folder user\gamedefs of NukemNet,
and choose the folder of NetPoP.exe there.


IF SOMETHING GOES WRONG
-----------------------
Tell us what you were doing, the mode, how many players there were, and what you saw.
F12 saves a picture in the folder "screenshots".
To save what the network does, start the game from a command window like this:

    NetPoP.exe > log.txt

Look at log.txt before sending it: it contains addresses of the room.

Known limits: it has not been tested much over the Internet yet.
There is no automatic opening of the router port.


CREDITS AND LICENSE
-------------------
Prince of Persia was created by Jordan Mechner and published by Broderbund.
NetPoP is based on SDLPoP, by NagyD and others: https://github.com/NagyD/SDLPoP
It is free software under the GNU GPL, version 3 or later, without any warranty.
The source code is in source.tar.xz, and the licenses in the folder "licenses".
This is an unofficial fan project.
