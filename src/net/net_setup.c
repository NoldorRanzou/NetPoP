/*
NetPoP: options of a room: when creating it, and between two matches.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net_setup.h"
#include "net.h"
#include "net_browser.h"
#include "net_cli.h"
#include "net_demo.h"
#include "net_game.h"
#include "net_pad.h"
#include "net_rooms.h"

typedef enum item_type {
	ITEM_MODE, ITEM_NAME, ITEM_PUBLIC, ITEM_PLAYERS, ITEM_SPECTATORS, ITEM_VOTES, ITEM_DEMOS, ITEM_MAP,
	ITEM_KILLS, ITEM_MINUTES, ITEM_HEALTH, ITEM_RESPAWN, ITEM_SHIELD, ITEM_POTIONS, ITEM_POTION_TIME, ITEM_SUICIDE, ITEM_UNARMED,
	ITEM_COUNT
} item_type;

typedef enum value_kind_type { KIND_OTHER, KIND_YES_NO, KIND_NUMBER } value_kind_type;

static const struct {
	const char* label;
	const char* help;
	value_kind_type kind;
	int* value;
	int min, max, step;
	const char* zero; // what 0 means
	bool in_room;     // it can be changed when the room is open
} items[ITEM_COUNT] = {
	[ITEM_MODE]        = {.label = "MODE"},
	[ITEM_NAME]        = {.label = "NAME OF THE ROOM"},
	[ITEM_PUBLIC]      = {"SHOW IN THE LIST", "No: the others need the address to enter.", KIND_YES_NO, &net_config.is_public},
	[ITEM_PLAYERS]     = {.label = "MAXIMUM PLAYERS", .help = "When the room is full, the others can only watch."},
	[ITEM_SPECTATORS]  = {.label = "SPECTATORS", .help = "How many people can watch without playing."},
	[ITEM_VOTES]       = {"VOTES", "The players can vote in the chat. !help shows how.", KIND_YES_NO, &net_config.votes, .in_room = true},
	[ITEM_DEMOS]       = {.label = "RECORDING", .help = "The players may record the matches.", .in_room = true},
	[ITEM_MAP]         = {.label = "MAP", .in_room = true},
	[ITEM_KILLS]       = {"KILLS TO WIN", "The first one to get them wins the match.", KIND_NUMBER, &net_config.match.kills, 0, 99, 1, "NO LIMIT", true},
	[ITEM_MINUTES]     = {"MINUTES", "How long a match can be.", KIND_NUMBER, &net_config.match.minutes, 0, 60, 1, "NO LIMIT", true},
	[ITEM_HEALTH]      = {"LIVES", "Hits that a player can take before dying.", KIND_NUMBER, &net_config.match.health, 1, 10, 1, NULL, true},
	[ITEM_RESPAWN]     = {"SECONDS TO COME BACK", "After dying.", KIND_NUMBER, &net_config.match.respawn, 1, 30, 1, NULL, true},
	[ITEM_SHIELD]      = {"SECONDS PROTECTED", "After coming back.", KIND_NUMBER, &net_config.match.shield, 0, 10, 1, "NONE", true},
	[ITEM_POTIONS]     = {.label = "POTIONS", .in_room = true},
	[ITEM_POTION_TIME] = {"SECONDS FOR A NEW POTION", "Until a potion comes back.", KIND_NUMBER, &net_config.match.potion_time, 0, 300, 5, "NEVER", true},
	[ITEM_SUICIDE]     = {"DYING ALONE COSTS A POINT", "Falls, spikes, giving up...", KIND_YES_NO, &net_config.match.suicide, .in_room = true},
	[ITEM_UNARMED]     = {"KILL THE UNARMED WITH A HIT", "Whoever has the sword put away dies at once.", KIND_YES_NO, &net_config.match.unarmed, .in_room = true},
};

static bool is_in_room = false;
static int selected = ITEM_MODE;
static int mode = NET_GAME_RACE; // or NET_ROOM_MODE_TEAMS
static char room_name[NET_ROOM_SIZE] = "";
static int map = -1; // map_count: all, one after the other
static bool was_changed;

static bool is_deathmatch(void) {
	return is_in_room ? net_is_deathmatch() : mode >= NET_GAME_DEATHMATCH;
}

static bool is_visible(int item) {
	if (is_in_room && !items[item].in_room) return false;
	if (item == ITEM_MAP && is_in_room) return is_deathmatch() && net_game_get_map_count() > 1;
	return item <= ITEM_MAP || is_deathmatch();
}

static void select_item(int step) {
	int item = selected;
	do item += step; while (item >= 0 && item < ITEM_COUNT && !is_visible(item));
	if (item >= 0 && item < ITEM_COUNT) selected = item;
}

static int get_max_players(void) {
	return MIN(net_config.max_players, net_get_mode_max_players(mode));
}

// How many choices there are for the map.
static int get_map_choices(void) {
	int count = net_game_get_map_count();
	return !is_in_room && is_deathmatch() && count > 1 ? count + 1 : count;
}

void net_setup_open(bool in_room) {
	is_in_room = in_room;
	was_changed = false;
	map = in_room ? net_game_get_next_map() : net_game_find_maps_for_room(mode);
	if (!is_visible(selected)) {
		selected = 0;
		while (!is_visible(selected)) ++selected;
	}
}

static int cycle(int value, int step, int count) {
	return count <= 0 ? 0 : (value + step + count) % count;
}

static void change(int step) {
	was_changed = true;
	int* value = items[selected].value;
	switch (items[selected].kind) {
		case KIND_YES_NO:
			*value = !*value;
			return;
		case KIND_NUMBER: {
			int size = items[selected].step;
			int next = step > 0 ? (*value / size + 1) * size : (*value + size - 1) / size * size - size;
			*value = MAX(items[selected].min, MIN(next, items[selected].max));
			return;
		}
		default:
			break;
	}
	switch (selected) {
		case ITEM_MODE:
			mode = cycle(mode, step, NET_ROOM_MODE_TEAMS + 1);
			map = net_game_find_maps_for_room(mode);
			break;
		case ITEM_PLAYERS:
			net_config.max_players = MAX(2, MIN(get_max_players() + step, net_get_mode_max_players(mode)));
			break;
		case ITEM_SPECTATORS: {
			int count = net_config.allow_spectators ? net_config.max_spectators : 0;
			count = MAX(0, MIN(count + step, 4));
			net_config.allow_spectators = count > 0;
			net_config.max_spectators = count;
			break;
		}
		case ITEM_DEMOS:
			net_demo_enabled = !net_demo_enabled;
			net_demo_setting_changed();
			break;
		case ITEM_MAP:
			map = cycle(map, step, get_map_choices());
			break;
		case ITEM_POTIONS:
			net_config.match.potions = cycle(net_config.match.potions, step, NET_POTIONS_NONE + 1);
			break;
	}
}

net_setup_action_type net_setup_key(int key) {
	switch (key) {
		case SDL_SCANCODE_UP:     select_item(-1); break;
		case SDL_SCANCODE_DOWN:   select_item(1); break;
		case SDL_SCANCODE_LEFT:
		case SDL_SCANCODE_RIGHT:
			if (selected == ITEM_NAME) return NET_SETUP_TYPE_NAME;
			change(key == SDL_SCANCODE_LEFT ? -1 : 1);
			break;
		case SDL_SCANCODE_RETURN: return NET_SETUP_ACCEPT;
		case SDL_SCANCODE_ESCAPE: return NET_SETUP_BACK;
	}
	return NET_SETUP_NOTHING;
}

const char* net_setup_get_name(void) {
	static char usual_name[NET_ROOM_SIZE];
	if (room_name[0] != '\0') return room_name;
	snprintf(usual_name, sizeof(usual_name), "%s's room", net_config.player_name);
	return usual_name;
}

void net_setup_set_name(const char* name) {
	if (strcmp(name, net_setup_get_name()) != 0) snprintf(room_name, sizeof(room_name), "%s", name);
}

bool net_setup_create_room(char* error, int error_size) {
	char name[NET_ROOM_SIZE];
	snprintf(name, sizeof(name), "%s", net_setup_get_name());
	net_game_save_config(); // votes and recording
	return net_game_create_room(mode, name, map, error, error_size);
}

void net_setup_close(void) {
	if (!is_in_room || !was_changed) return;
	was_changed = false;
	if (is_visible(ITEM_MAP) && map != net_game_get_next_map()) net_game_choose_map(map);
	net_send_text(-1, "The host has changed the options of the match");
}

// ---- Drawing ----

static void get_map_text(char* text, int size) {
	char name[NET_MAP_NAME_SIZE] = "";
	if (map >= net_game_get_map_count()) {
		snprintf(text, size, "%s", net_game_get_map_count() == 0 ? "ORIGINAL" : "ALL, ONE AFTER THE OTHER");
		return;
	}
	net_game_get_map(map, name, sizeof(name));
	const char* note = strcmp(name, "arena1") == 0 ? " (UP TO 8)" : strcmp(name, "arena2") == 0 ? " (2 TO 4)" : "";
	snprintf(text, size, "%s%s", name[0] == '\0' ? "ORIGINAL" : name, note);
}

static void get_text(int item, char* text, int size) {
	static const char* const modes[] = {"RACE", "CO-OP", "DEATHMATCH", "TEAM DEATHMATCH"};
	static const char* const potions[] = {"ALL", "ORIGINAL", "ONLY HEALING", "NONE"};
	int value = items[item].value != NULL ? *items[item].value : 0;
	switch (items[item].kind) {
		case KIND_YES_NO:
			snprintf(text, size, "%s", value ? "YES" : "NO");
			return;
		case KIND_NUMBER:
			if (value == 0 && items[item].zero != NULL) snprintf(text, size, "%s", items[item].zero);
			else snprintf(text, size, "%d", value);
			return;
		default:
			break;
	}
	switch (item) {
		case ITEM_MODE:       snprintf(text, size, "%s", modes[mode]); break;
		case ITEM_NAME:       snprintf(text, size, "%s", net_setup_get_name()); break;
		case ITEM_DEMOS:      snprintf(text, size, "%s", net_demo_enabled ? "YES" : "NO"); break;
		case ITEM_MAP:        get_map_text(text, size); break;
		case ITEM_POTIONS:    snprintf(text, size, "%s", potions[net_config.match.potions]); break;
		case ITEM_PLAYERS:    snprintf(text, size, "%d", get_max_players()); break;
		case ITEM_SPECTATORS:
			if (net_config.allow_spectators && net_config.max_spectators > 0) snprintf(text, size, "UP TO %d", net_config.max_spectators);
			else snprintf(text, size, "NO");
			break;
	}
}

static const char* get_help(void) {
	static const char* const mode_help[] = {
		"Up to 8 players. The first one to finish wins.",
		"Up to 4 players go through the levels together.",
		"Up to 8 players fight in an arena.",
		"Red against blue in an arena, up to 8 players.",
	};
	static const char* const potion_help[] = {
		"The original ones, and also strength, shield and shadow.",
		"Without strength, shield and shadow.",
		"Only healing, extra life and the one of the gate.",
		"There are no potions.",
	};
	switch (selected) {
		case ITEM_MODE:    return mode_help[mode];
		case ITEM_NAME:    return net_pad_is_used() ? "Right: change it." : "Left or right: write another one.";
		case ITEM_MAP:     return is_in_room ? "For the next match." : "They are the .dat files of the folder \"levels\".";
		case ITEM_POTIONS: return potion_help[net_config.match.potions];
		default:           return items[selected].help;
	}
}

void net_setup_draw(void) {
	char text[96], value[80];
	net_browser_draw_line(8, 312, 5, halign_center, is_in_room ? "OPTIONS OF THE NEXT MATCH" : "NEW ROOM", color_14_brightyellow);
	int y = 16;
	int count = 0;
	for (int item = 0; item < ITEM_COUNT; ++item) count += is_visible(item);
	int height = count > 16 ? 9 : 10;
	for (int item = 0; item < ITEM_COUNT; ++item) {
		if (!is_visible(item)) continue;
		bool is_selected = item == selected;
		int color = is_selected ? color_15_brightwhite : color_7_lightgray;
		if (is_selected) {
			rect_type bar = {(short)(y - 1), 4, (short)(y + height - 1), 316};
			draw_rect_with_alpha(&bar, color_1_blue, 255);
		}
		const char* label = item != ITEM_MAP ? items[item].label : is_in_room ? "NEXT MAP" : is_deathmatch() ? "MAP" : "LEVELS";
		net_browser_draw_line(10, 190, y, halign_left, label, color);
		get_text(item, value, sizeof(value));
		snprintf(text, sizeof(text), is_selected ? "< %s >" : "%s", value);
		net_browser_draw_line(item == ITEM_MAP || item == ITEM_NAME ? 116 : 190, 310, y, halign_right, text, color);
		y += height;
	}
	net_browser_draw_line(8, 312, 180, halign_center, get_help(), color_11_brightcyan);
	const char* footer = is_in_room ? (net_pad_is_used() ? "LEFT, RIGHT: CHANGE   A: ACCEPT" : "LEFT, RIGHT: CHANGE   ENTER: ACCEPT")
		: net_pad_is_used() ? "LEFT, RIGHT: CHANGE   A: CREATE   B: CLOSE" : "LEFT, RIGHT: CHANGE   ENTER: CREATE   ESC: BACK";
	net_browser_draw_line(8, 312, 191, halign_center, footer, color_14_brightyellow);
}
