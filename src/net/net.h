/*
NetPoP: conexion entre jugadores con ENet.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

#define NET_MAX_PLAYERS 8

// Abre la sala o empieza a conectar, segun net_config. No espera a que termine la conexion.
// levels_crc identifica los niveles en uso: todos los jugadores deben tener los mismos.
bool net_start(uint32_t levels_crc, char* error, int error_size);

// Atiende los mensajes pendientes sin esperar. Hay que llamarla muy a menudo.
// Devuelve true si cambio el texto de net_get_status().
bool net_update(void);

// Avisa a los demas de que nos vamos y cierra la red. Se puede llamar aunque no haya red.
void net_shutdown(void);

// Texto corto con el estado actual, para el titulo de la ventana.
const char* net_get_status(void);

#endif
