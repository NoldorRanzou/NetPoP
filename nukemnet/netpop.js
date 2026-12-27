// NetPoP: Prince of Persia with online multiplayer (based on SDLPoP).
// Copy this file to NukemNet's "user/gamedefs" folder and restart NukemNet.
// Translates each NukemNet room into NetPoP.exe's command-line options:
//   Host:    NetPoP.exe -name <nickname> -room <room> -host <port>
//   Others:  NetPoP.exe -name <nickname> -connect <ip>:<port>
module.exports = function () {

    const multi = ['multiplayer'];
    const multiAndSingle = ['multiplayer', 'singleplayer'];

    return {
        name: 'Prince of Persia (NetPoP)',
        get: [],
        executables: {
            netpop: {
                name: 'NetPoP',
                maxPlayers: 8,
                midGameJoin: true,
                networking: {modes: ['cs'], udpPort: {port: 27015}},
                files: {
                    main: {path: 'NetPoP.exe'},
                },
                runnables: {
                    // The other players start once the host's room is open
                    multiplayer: {file: 'main', waitForListenPortOnProto: 'udp'},
                    singleplayer: {file: 'main'},
                },
                parameters: {
                    name: {order: -150, modeSupport: multi, type: 'static', for: 'private',
                        value: c => ['-name', String(c.MyName || 'Player')]},

                    host: {order: -100, modeSupport: multi, type: 'static', for: 'host-only-private',
                        value: c => ['-room', String(c.GameRoom.ChanName || 'NukemNet').replace(/^#/, ''),
                                     '-host', String(c.GameRoom.MyPort)]},

                    connect: {order: -100, modeSupport: multi, type: 'static', for: 'client-only-private',
                        value: c => ['-connect', `${c.GameRoom.DestIp}:${c.GameRoom.DestPort}`]},

                    // With "res", NukemNet sends the file to players who don't have it
                    levelset: {order: 10, modeSupport: multiAndSingle, type: 'file', res: 'maps', for: 'shared',
                        label: 'Levels', optional: true,
                        description: 'Custom LEVELS.DAT file (for example, made with apoplexy). Empty = original levels',
                        props: {filters: [{name: 'Level files', extensions: ['dat']}]},
                        value: c => ['-levelset', c.value]},
                },
                tips: {html: 'Point NukemNet to the folder that has NetPoP.exe. All players need the same levels.'},
            },
        },
    };
};
