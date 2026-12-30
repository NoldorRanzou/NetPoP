// NetPoP: Prince of Persia with online multiplayer (based on SDLPoP).
// Copy this file to NukemNet's "user/gamedefs" folder and restart NukemNet.
// Translates each NukemNet room into NetPoP.exe's command-line options:
//   Host:    NetPoP.exe -name <nickname> -room <room> -host <port> -mode <race, coop or deathmatch>
//   Others:  NetPoP.exe -name <nickname> -connect <ip>:<port>
module.exports = function () {

    const multi = ['multiplayer'];
    const multiAndSingle = ['multiplayer', 'singleplayer'];

    // Rules of a deathmatch. Only the host chooses them; NetPoP sends them to the others.
    // Those left empty use NetPoP's default value.
    const number = (order, option, label, min, max, delta, description) => ({order, modeSupport: multi, type: 'numrange',
        for: 'host-only-shared', label, optional: true, min, max, delta, description, value: c => [option, String(c.value)]});
    const onlyDedicated = {dependsOn: {params: 'dedicated', show: c => !!c?.ParamEl?.dedicated}};
    const matchParameters = {
        teams: {order: 19, modeSupport: multi, type: 'boolean', for: 'host-only-shared', addFalse: true, label: 'Teams',
            description: 'Team Deathmatch: red against blue', value: c => ['-teams', c.value ? '1' : '0']},
        // Each player picks it in the room's left panel; it only shows up when the host ticks Teams
        team: {order: -120, modeSupport: multi, type: 'choice', for: 'participant', label: 'Team', optional: false,
            description: 'Your team and color (Teams is on). In the game: F7 to change',
            value: c => ['-team', c.value],
            choices: [{label: 'Auto', value: 'auto'}, {label: 'Red', value: 'red'}, {label: 'Blue', value: 'blue'}],
            dependsOn: {params: 'teams', show: c => !!c?.ParamEl?.teams}},
        maps: {order: 17, modeSupport: multi, type: 'file', allowMultiple: true, for: 'host-only-shared', label: 'Maps', optional: true,
            description: 'Level files that are played one after the other, in this order. Players receive them from the host. They replace "Arena" and "Levels"',
            props: {filters: [{name: 'Level files', extensions: ['dat']}]},
            value: c => ['-map', c.value]},
        arena: {order: 18, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Arena', optional: true,
            description: 'Which arena, if no other levels are chosen. With several, each match has a different one. Default: big',
            value: c => c.value === 'cycle' ? ['-map', 'arena1', '-map', 'arena2'] : c.value === 'all' ? ['-map', 'all'] : ['-arena', c.value],
            choices: [{label: 'Big (up to 8 players)', value: '1'}, {label: 'Small (2 to 4 players)', value: '2'},
                {label: 'Both, one after the other', value: 'cycle'}, {label: 'All those in the "levels" folder', value: 'all'}]},
        kills: number(20, '-kills', 'Kills', 0, 99, 1, 'Kills of a player, or of a team, to win a match (0 = no limit). Default: 10'),
        minutes: number(21, '-minutes', 'Minutes', 0, 60, 1, 'Longest duration of a match (0 = no limit). Default: 10'),
        potions: {order: 22, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Potions', optional: true,
            description: 'Which potions there are in the arena. Default: all',
            value: c => ['-potions', c.value],
            choices: [{label: 'All', value: 'all'}, {label: 'Original ones', value: 'original'},
                {label: 'Healing only', value: 'healing'}, {label: 'None', value: 'none'}]},
        potiontime: number(23, '-potiontime', 'Potion Time', 0, 300, 5,
            'Seconds until a potion comes back (0 = never). The extra life takes three times as long. Default: 20'),
        health: number(24, '-health', 'Health', 1, 10, 1, 'Hit points of each player. Default: 3'),
        respawn: number(25, '-respawn', 'Respawn Time', 1, 30, 1, 'Seconds until a dead player comes back. Default: 3'),
        shield: number(26, '-shield', 'Shield Time', 0, 10, 1, 'Seconds of protection after coming back. Default: 2'),
        suicide: {order: 27, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Suicide Penalty', optional: true,
            description: 'Dying without another player\'s help costs 1 kill. Default: on',
            value: c => ['-suicide', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},
        unarmed: {order: 28, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Unarmed Kill', optional: true,
            description: 'One hit kills a player whose sword is put away, as in the original game. Default: off',
            value: c => ['-unarmed', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},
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

                // Each player decides in the room's left panel
                spectate: {order: -130, modeSupport: multi, type: 'boolean', for: 'participant', label: 'Spectator',
                    description: 'Join to watch. In the game: F8 to play, left and right arrows to see another player',
                    value: ['-spectate']},

                host: {order: -100, modeSupport: multi, type: 'static', for: 'host-only-private',
                    value: c => ['-room', String(c.GameRoom.ChanName || 'NukemNet').replace(/^#/, ''),
                                 '-host', String(c.GameRoom.MyPort),
                                 '-mode', mode, '-nukemnet']},

                connect: {order: -100, modeSupport: multi, type: 'static', for: 'client-only-private',
                    value: c => ['-connect', `${c.GameRoom.DestIp}:${c.GameRoom.DestPort}`]},

                // The host only runs the server: the others play, and it doesn't take up a place
                dedicated: {order: -90, modeSupport: multi, type: 'boolean', for: 'host-only-shared', label: 'Dedicated Server',
                    description: 'The host does not play. Matches start by themselves, 10 seconds after there are enough players',
                    value: ['-dedicated']},
                minplayers: {...number(-89, '-minplayers', 'Min Players', 1, 8, 1, 'Dedicated server: players needed to start a match. Default: 1'), ...onlyDedicated},
                video: {order: -88, modeSupport: multi, type: 'boolean', for: 'host-only-shared', label: 'Server Video',
                    description: 'Dedicated server: opens a window that follows the players, for streaming', value: ['-video', '1'], ...onlyDedicated},
                audio: {order: -87, modeSupport: multi, type: 'boolean', for: 'host-only-shared', label: 'Server Audio',
                    description: 'Dedicated server: with sound, for streaming', value: ['-audio', '1'], ...onlyDedicated},

                public: {order: 29, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Public Room', optional: true,
                    description: 'The room also appears in NetPoP\'s own room list (F2 in the game). Default: on',
                    value: c => ['-public', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},

                // The host's choice. Those left empty use NetPoP's default value.
                maxplayers: number(29.5, '-maxplayers', 'Max Players', 2, mode === 'coop' ? 4 : 8, 1,
                    `How many people can play at the same time. When the room is full, the others can only watch. Default: ${mode === 'coop' ? 4 : 8}`),
                allowspec: {order: 30, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Allow Spectators', optional: true,
                    description: 'People can watch the game without playing. Default: on',
                    value: c => ['-allowspec', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},
                maxspec: number(31, '-maxspec', 'Max Spectators', 0, 4, 1, 'How many people can watch at the same time. Default: 4'),

                demos: {order: 32, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Record Matches', optional: true,
                    description: 'The players may record the matches (demos) and watch them later with F3 on the title screen. Default: on',
                    value: c => ['-demos', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},

                votes: {order: 33, modeSupport: multi, type: 'choice', for: 'host-only-shared', label: 'Votes', optional: true,
                    description: 'The players may vote with commands in the chat: !map, !kick, !restart... !help shows them. Default: on',
                    value: c => ['-votes', c.value], choices: [{label: 'On', value: '1'}, {label: 'Off', value: '0'}]},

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
            netpop: makeExec('NetPoP - Race (8 players + 4 spectators)', 12, 'race'),
            netpopcoop: makeExec('NetPoP - Co-op campaign (4 players + 4 spectators)', 8, 'coop'),
            netpopdm: makeExec('NetPoP - Deathmatch (8 players + 4 spectators)', 12, 'deathmatch'),
        },
    };
};
