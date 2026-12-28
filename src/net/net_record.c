/*
NetPoP: files with recorded matches (demos).
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The file starts with the magic text and the information. Then, for each message:
time since the previous one (7 bits in each byte, the last one without the highest bit), slot, size (2 bytes),
and the contents in pieces: how many bytes haven't changed, how many have, and these.
*/
#include "net_record.h"

#include <string.h>

static const char magic[8] = {'N', 'e', 't', 'P', 'o', 'P', 'd', '1'};
#define INFO_SIZE (3 + 8 + NET_ROOM_SIZE + NET_NAME_SIZE)
#define DURATION_POSITION ((long)sizeof(magic)) // it is written again at the end
#define MAX_PIECE 255

static void put_number(uint8_t* bytes, uint64_t value, int size) {
	for (int i = 0; i < size; ++i) bytes[i] = (uint8_t)(value >> (8 * i));
}

static uint64_t get_number(const uint8_t* bytes, int size) {
	uint64_t value = 0;
	for (int i = 0; i < size; ++i) value |= (uint64_t)bytes[i] << (8 * i);
	return value;
}

bool net_record_write_duration(FILE* file, uint32_t duration) {
	uint8_t bytes[4];
	put_number(bytes, duration, 4);
	return fseek(file, DURATION_POSITION, SEEK_SET) == 0 && fwrite(bytes, sizeof(bytes), 1, file) == 1;
}

bool net_record_write_info(FILE* file, const net_record_info_type* info) {
	uint8_t bytes[INFO_SIZE] = {info->version, info->mode, info->recorder};
	put_number(&bytes[3], info->date, 8);
	snprintf((char*)&bytes[11], NET_ROOM_SIZE, "%s", info->room);
	snprintf((char*)&bytes[11 + NET_ROOM_SIZE], NET_NAME_SIZE, "%s", info->player);
	return fwrite(magic, sizeof(magic), 1, file) == 1 && net_record_write_duration(file, info->duration) &&
		fwrite(bytes, sizeof(bytes), 1, file) == 1;
}

bool net_record_read_info(FILE* file, net_record_info_type* info) {
	uint8_t start[sizeof(magic) + 4], bytes[INFO_SIZE];
	memset(info, 0, sizeof(*info));
	if (fread(start, sizeof(start), 1, file) != 1 || memcmp(start, magic, sizeof(magic)) != 0) return false;
	if (fread(bytes, sizeof(bytes), 1, file) != 1) return false;
	info->duration = (uint32_t)get_number(&start[sizeof(magic)], 4);
	info->version = bytes[0];
	info->mode = bytes[1];
	info->recorder = bytes[2];
	info->date = get_number(&bytes[3], 8);
	memcpy(info->room, &bytes[11], NET_ROOM_SIZE - 1);
	memcpy(info->player, &bytes[11 + NET_ROOM_SIZE], NET_NAME_SIZE - 1);
	return true;
}

bool net_record_write(FILE* file, net_record_codec_type* codec, uint32_t time, int slot, const uint8_t* data, int size) {
	uint8_t out[NET_RECORD_MAX_SIZE * 2 + 16]; // at worst, two bytes more for each byte that has changed alone
	int length = 0;
	if (size < 1 || size > NET_RECORD_MAX_SIZE || slot < 0 || slot >= NET_RECORD_SLOTS) return false;
	uint8_t* last = codec->last[slot];
	uint32_t passed = time - codec->time;
	codec->time = time;
	for (; passed >= 0x80; passed >>= 7) out[length++] = (uint8_t)(passed | 0x80);
	out[length++] = (uint8_t)passed;
	out[length++] = (uint8_t)slot;
	put_number(&out[length], (uint64_t)size, 2);
	length += 2;
	for (int i = 0; i < size;) {
		int same = 0, changed = 0;
		while (i + same < size && same < MAX_PIECE && data[i + same] == last[i + same]) ++same;
		i += same;
		// One equal byte alone is not worth a new piece.
		while (i + changed < size && changed < MAX_PIECE &&
			(data[i + changed] != last[i + changed] || (i + changed + 1 < size && data[i + changed + 1] != last[i + changed + 1]))) ++changed;
		out[length++] = (uint8_t)same;
		out[length++] = (uint8_t)changed;
		memcpy(&out[length], &data[i], (size_t)changed);
		length += changed;
		i += changed;
	}
	if (slot != 0) memcpy(last, data, (size_t)size);
	return fwrite(out, (size_t)length, 1, file) == 1;
}

bool net_record_read(FILE* file, net_record_codec_type* codec, uint32_t* time, uint8_t* data, int* size) {
	uint8_t bytes[3];
	uint32_t passed = 0;
	for (int shift = 0; ; shift += 7) {
		int c = fgetc(file);
		if (c == EOF || shift > 28) return false;
		passed |= (uint32_t)(c & 0x7F) << shift;
		if ((c & 0x80) == 0) break;
	}
	if (fread(bytes, sizeof(bytes), 1, file) != 1) return false;
	int slot = bytes[0];
	int length = (int)get_number(&bytes[1], 2);
	if (slot >= NET_RECORD_SLOTS || length < 1 || length > NET_RECORD_MAX_SIZE) return false;
	uint8_t* last = codec->last[slot];
	memcpy(data, last, (size_t)length);
	for (int i = 0; i < length;) {
		int same = fgetc(file);
		int changed = fgetc(file);
		if (same == EOF || changed == EOF || same + changed == 0 || i + same + changed > length) return false;
		i += same;
		if (changed > 0 && fread(&data[i], (size_t)changed, 1, file) != 1) return false;
		i += changed;
	}
	if (slot != 0) memcpy(last, data, (size_t)length);
	codec->time += passed;
	*time = codec->time;
	*size = length;
	return true;
}
