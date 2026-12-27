/*
NetPoP: union entre el juego (SDLPoP) y el modulo de red.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#ifndef NET_GAME_H
#define NET_GAME_H

// Se llama en main(), antes de que SDLPoP lea sus opciones.
void net_game_parse_options(int* argc, char** argv);

// Se llama una vez, cuando la ventana y las opciones del juego ya estan listas.
void net_game_start(void);

// Se llama cada vez que el juego atiende el teclado, tambien durante las pausas.
void net_game_update(void);

// Abre el archivo de -levelset, o devuelve NULL si no se uso esa opcion.
// Hay que abrirlo despues de LEVELS.DAT: el ultimo abierto tiene preferencia,
// y los niveles que le falten se toman de los originales.
dat_type* net_game_open_levelset(void);

#endif
