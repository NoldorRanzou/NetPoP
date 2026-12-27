// NetPoP: Prince of Persia con multijugador online (basado en SDLPoP).
// Copia este archivo en la carpeta "user/gamedefs" de NukemNet y reinicia NukemNet.
// Traduce cada sala de NukemNet a las opciones de arranque de NetPoP.exe:
//   Anfitrion: NetPoP.exe -name <apodo> -room <sala> -host <puerto>
//   Los demas: NetPoP.exe -name <apodo> -connect <ip>:<puerto>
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
                    // Los demas jugadores arrancan cuando la sala del anfitrion ya esta abierta
                    multiplayer: {file: 'main', waitForListenPortOnProto: 'udp'},
                    singleplayer: {file: 'main'},
                },
                parameters: {
                    name: {order: -150, modeSupport: multi, type: 'static', for: 'private',
                        value: c => ['-name', String(c.MyName || 'Jugador')]},

                    host: {order: -100, modeSupport: multi, type: 'static', for: 'host-only-private',
                        value: c => ['-room', String(c.GameRoom.ChanName || 'NukemNet').replace(/^#/, ''),
                                     '-host', String(c.GameRoom.MyPort)]},

                    connect: {order: -100, modeSupport: multi, type: 'static', for: 'client-only-private',
                        value: c => ['-connect', `${c.GameRoom.DestIp}:${c.GameRoom.DestPort}`]},

                    // Con "res", NukemNet envia el archivo a los jugadores que no lo tengan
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
