// NetPoP: Prince of Persia with online multiplayer (based on SDLPoP).
// Copy this file to NukemNet's "user/gamedefs" folder and restart NukemNet.
// Translates each NukemNet room into NetPoP.exe's command-line options:
//   Host:    NetPoP.exe -name <nickname> -room <room> -host <port> -mode <race, coop or deathmatch>
//   Others:  NetPoP.exe -name <nickname> -connect <ip>:<port>
module.exports = function () {

    const multi = ['multiplayer'];
    const multiAndSingle = ['multiplayer', 'singleplayer'];

    // Only for deathmatch
    const matchParameters = {
        kills: {order: 20, modeSupport: multi, type: 'numrange', for: 'host-only-shared', label: 'Kills',
            optional: true, min: 1, max: 99, delta: 1,
            description: 'Kills to win a match (10 if empty)', value: c => ['-kills', String(c.value)]},
        minutes: {order: 21, modeSupport: multi, type: 'numrange', for: 'host-only-shared', label: 'Minutes',
            optional: true, min: 1, max: 60, delta: 1,
            description: 'Longest duration of a match (10 if empty)', value: c => ['-minutes', String(c.value)]},
    };

    function makeExec(label, maxPlayers, mode) {
        return {
            name: label,
            maxPlayers,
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
                                 '-host', String(c.GameRoom.MyPort),
                                 '-mode', mode]},

                connect: {order: -100, modeSupport: multi, type: 'static', for: 'client-only-private',
                    value: c => ['-connect', `${c.GameRoom.DestIp}:${c.GameRoom.DestPort}`]},

                ...(mode === 'deathmatch' ? matchParameters : {}),

                // With "res", NukemNet sends the file to players who don't have it
                levelset: {order: 10, modeSupport: multiAndSingle, type: 'file', res: 'maps', for: 'shared',
                    label: 'Levels', optional: true,
                    description: 'Custom LEVELS.DAT file (for example, made with apoplexy). Empty = original levels, or the sample arena in deathmatch',
                    props: {filters: [{name: 'Level files', extensions: ['dat']}]},
                    value: c => ['-levelset', c.value]},
            },
            tips: {html: 'Point NukemNet to the folder that has NetPoP.exe. The host sends the levels to whoever has different ones.'},
        };
    }

    return {
        name: 'Prince of Persia (NetPoP)',
        get: [],
        executables: {
            netpop: makeExec('NetPoP - Race (up to 8)', 8, 'race'),
            netpopcoop: makeExec('NetPoP - Co-op campaign (2 to 4)', 4, 'coop'),
            netpopdm: makeExec('NetPoP - Deathmatch (2 to 8)', 8, 'deathmatch'),
        },
    };
};
