/*
NetPoP: messages about rooms, used by the game and by the master server.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifdef _WIN32
#define _CRT_RAND_S // rand_s()
#endif
#include "net_rooms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOMS_MAGIC 0x534D504Eu // "NPMS"
#define ROOMS_VERSION 1

void net_rooms_put_u8(net_rooms_packet_type* p, uint8_t value) {
	if (p->size >= NET_ROOMS_PACKET_MAX) { p->error = true; return; }
	p->data[p->size++] = value;
}

void net_rooms_put_u16(net_rooms_packet_type* p, uint16_t value) {
	net_rooms_put_u8(p, (uint8_t)value);
	net_rooms_put_u8(p, (uint8_t)(value >> 8));
}

void net_rooms_put_u32(net_rooms_packet_type* p, uint32_t value) {
	net_rooms_put_u16(p, (uint16_t)value);
	net_rooms_put_u16(p, (uint16_t)(value >> 16));
}

uint8_t net_rooms_get_u8(net_rooms_packet_type* p) {
	if (p->pos >= p->size) { p->error = true; return 0; }
	return p->data[p->pos++];
}

uint16_t net_rooms_get_u16(net_rooms_packet_type* p) {
	uint16_t low = net_rooms_get_u8(p);
	return (uint16_t)(low | net_rooms_get_u8(p) << 8);
}

uint32_t net_rooms_get_u32(net_rooms_packet_type* p) {
	uint32_t low = net_rooms_get_u16(p);
	return low | (uint32_t)net_rooms_get_u16(p) << 16;
}

static void put_text(net_rooms_packet_type* p, const char* text) {
	size_t length = strlen(text);
	net_rooms_put_u8(p, (uint8_t)length);
	for (size_t i = 0; i < length; ++i) net_rooms_put_u8(p, (uint8_t)text[i]);
}

static void get_text(net_rooms_packet_type* p, char* dst, int size) {
	char text[256];
	int length = net_rooms_get_u8(p);
	for (int i = 0; i < length; ++i) text[i] = (char)net_rooms_get_u8(p);
	text[length] = '\0';
	net_rooms_copy_text(dst, size, text);
}

void net_rooms_copy_text(char* dst, int size, const char* src) {
	int length = 0;
	for (; *src != '\0' && length < size - 1; ++src) {
		unsigned char c = (unsigned char)*src;
		if (c >= 0x20 && c != 0x7F) dst[length++] = *src;
	}
	if (*src != '\0') { // don't cut a multi-byte letter in half
		while (length > 0 && ((unsigned char)*src & 0xC0) == 0x80) src = &dst[--length];
	}
	dst[length] = '\0';
}

void net_rooms_begin(net_rooms_packet_type* p, int type) {
	memset(p, 0, sizeof(*p));
	net_rooms_put_u32(p, ROOMS_MAGIC);
	net_rooms_put_u8(p, ROOMS_VERSION);
	net_rooms_put_u8(p, (uint8_t)type);
}

int net_rooms_read_type(net_rooms_packet_type* p) {
	p->pos = 0;
	p->error = false;
	if (net_rooms_get_u32(p) != ROOMS_MAGIC || net_rooms_get_u8(p) != ROOMS_VERSION) return 0;
	int type = net_rooms_get_u8(p);
	return p->error ? 0 : type;
}

void net_rooms_put_info(net_rooms_packet_type* p, const net_room_info_type* info) {
	net_rooms_put_u32(p, info->id);
	net_rooms_put_u8(p, info->version);
	net_rooms_put_u8(p, info->mode);
	net_rooms_put_u8(p, info->source);
	net_rooms_put_u8(p, info->players);
	net_rooms_put_u8(p, info->max_players);
	net_rooms_put_u8(p, info->spectators);
	net_rooms_put_u8(p, info->max_spectators);
	net_rooms_put_u8(p, info->playing);
	net_rooms_put_u32(p, info->levels_crc);
	put_text(p, info->name);
	put_text(p, info->levels);
}

void net_rooms_get_info(net_rooms_packet_type* p, net_room_info_type* info) {
	memset(info, 0, sizeof(*info));
	info->id = net_rooms_get_u32(p);
	info->version = net_rooms_get_u8(p);
	info->mode = net_rooms_get_u8(p);
	info->source = net_rooms_get_u8(p);
	info->players = net_rooms_get_u8(p);
	info->max_players = net_rooms_get_u8(p);
	info->spectators = net_rooms_get_u8(p);
	info->max_spectators = net_rooms_get_u8(p);
	info->playing = net_rooms_get_u8(p);
	info->levels_crc = net_rooms_get_u32(p);
	get_text(p, info->name, sizeof(info->name));
	get_text(p, info->levels, sizeof(info->levels));
}

void net_rooms_pad(net_rooms_packet_type* p, int size) {
	while (p->size < size) net_rooms_put_u8(p, 0);
}

uint32_t net_rooms_random(void) {
	uint32_t value = 0;
#ifdef _WIN32
	unsigned int number = 0;
	rand_s(&number);
	value = number;
#else
	FILE* file = fopen("/dev/urandom", "rb");
	if (file == NULL || fread(&value, sizeof(value), 1, file) != 1) {
		fprintf(stderr, "NetPoP: could not read random numbers.\n");
		exit(1);
	}
	fclose(file);
#endif
	return value;
}
