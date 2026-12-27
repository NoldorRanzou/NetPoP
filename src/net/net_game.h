/*
NetPoP: union entre el juego (SDLPoP) y el modulo de red.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#ifndef NET_GAME_H
#define NET_GAME_H

// Se llama en main(), antes de que SDLPoP lea sus opciones.
void net_game_parse_options(int* argc, char** argv);

// Devuelve true si el juego se abrio con -host o -connect.
bool net_game_is_online(void);

// Se llama una vez, cuando la ventana y las opciones del juego ya estan listas.
void net_game_start(void);

// Se llama cada vez que el juego atiende el teclado, tambien durante las pausas.
void net_game_update(void);

// Se llama al empezar una partida nueva, cuando ya se ha puesto el reloj a su valor inicial.
void net_game_new_game(int level);

// Se llama una vez por fotograma mientras se juega un nivel.
void net_game_tick(void);

// Se llama al dibujar los personajes: anade a los demas jugadores que esten en la misma habitacion.
void net_game_draw_players(void);

// Se llama en la pantalla de titulo al pulsar una tecla. Devuelve false si hay que esperar al anfitrion.
bool net_game_may_start(void);

// Se llama al leer los controles. Si el anfitrion ha dado la salida, empieza la partida y no regresa.
void net_game_check_race(void);

// Se llama al terminar un nivel, o con NET_GAME_END al terminar el juego.
#define NET_GAME_END 16
void net_game_level_finished(int level);

// Abre el archivo de -levelset, o devuelve NULL si no se uso esa opcion.
// Hay que abrirlo despues de LEVELS.DAT: el ultimo abierto tiene preferencia,
// y los niveles que le falten se toman de los originales.
dat_type* net_game_open_levelset(void);

#endif
