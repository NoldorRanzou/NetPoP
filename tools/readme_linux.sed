# NetPoP: turns doc/release_readme.txt and doc/server_readme.txt into those of the packages for Linux.
s/, for 64-bit Windows 10 and 11/, for 64-bit Linux (x86_64)/
s/^1\. Extract the whole zip into a folder of your own, for example .*/1. Extract the package into a folder of your own:  tar xzf NetPoP-*-linux-x86_64.tar.gz/
s/^   Don't run the game from inside the zip.*/   You must be able to write in it. Nothing else has to be installed./
s/^2\. Open NetPoP\.exe\./2. Open the program NetPoP of that folder, or write .\/NetPoP in a terminal./
/^   If Windows shows/d
/^   Only go on if you trust/d
s/^3\. If Windows asks whether.*/3. If your system has a firewall, it must allow UDP. Rooms use port 27015./
s/You can create it with Notepad:/You can create it with any text editor:/
s/with Notepad/with a text editor/
s/You can also drop a file \.npd on NetPoP\.exe\./You can also write .\/NetPoP file.npd/
s/levels\\arena1\.dat/levels\/arena1.dat/
s/in a command window or a shortcut:/in a terminal:/
s/start the game from a command window like this:/start the game from a terminal like this:/
s/^3\. Open a command window in the folder, and write for example:/3. Open a terminal in the folder, and write for example:/
/^NUKEMNET$/,/^and choose the folder of/d
s/^computer (VPS)\. To play, download the other one, .*/computer (VPS). To play, download the other one, NetPoP-<version>-linux-x86_64.tar.gz./
s/^It needs 64-bit Windows .*/It needs 64-bit Linux (x86_64) with glibc 2.31 or later, for example Debian 11 or Ubuntu 20.04./
s/^1\. Extract the whole folder\. .*/1. Extract the package:  tar xzf NetPoP-Server-*-linux-x86_64.tar.gz/
/^There are two processes with the name/,/^or a task keeps your server open/c\
The new version takes the place of the old one in the same process, so the program or the\
service that keeps your server open doesn't notice. It needs curl or wget, and permission to\
write in the folder.\
\
To keep the server always open with systemd, create /etc/systemd/system/netpop.service, with\
your own user and folder, and then write: sudo systemctl enable --now netpop\
\
    [Unit]\
    Description=NetPoP server\
    After=network-online.target\
    Wants=network-online.target\
    [Service]\
    User=netpop\
    WorkingDirectory=/home/netpop/NetPoP-Server\
    ExecStart=/home/netpop/NetPoP-Server/NetPoP-Server -dedicated 27015 -mode deathmatch\
    Restart=always\
    [Install]\
    WantedBy=multi-user.target\
\
Its messages are in:  journalctl -u netpop -f\
A service has no window for the commands. To have it, start the server inside screen or tmux.
s/NetPoP-Server\.exe/.\/NetPoP-Server/g
s/NetPoP-Master\.exe/.\/NetPoP-Master/g
s/NetPoP\.exe/.\/NetPoP/g
