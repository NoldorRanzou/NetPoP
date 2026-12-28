/*
NetPoP: room list on the title screen (F2): find, join, watch and create rooms.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net.h"
#include "net_browser.h"
#include "net_chat.h"
#include "net_cli.h"
#include "net_demo.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_lobby.h"
#include "net_pad.h"
#include "net_race.h"
#include "net_setup.h"
#include "net_update.h"

extern char last_text_input; // seg009.c

#define VISIBLE_ROOMS 11
#define VISIBLE_REPLAYS 12
#define IGNORE_KEYS_MS 700 // after closing: the key may still be held down, and any key starts the game
#define REDRAW_MS 100

static enum { CLOSED, LIST, NEW_ROOM, OPTIONS, EDIT_NAME, EDIT_ADDRESS, EDIT_ROOM_NAME, JOINING, IN_ROOM, REPLAYS } screen = CLOSED;
static int selected_replay = 0;
static int first_replay = 0;
static bool delete_asked = false;
static bool return_to_replays = false; // a replay is playing: come back to the list after it
static bool is_title = false;
static bool is_logo = false; // the title shows the logo, and not the story or the demo
static uint32_t selected_id;
static int selected = 0;
static int first_visible = 0;
static bool wants_lobby = false; // as soon as we are in the room
static char typed[128];
static char message[256] = "";
static Uint32 close_time = 0;
static bool forced_lobby = false;
static enum { NO_BOX, NAME_BOX, CHAT_BOX, TEAM_CHAT_BOX } box = NO_BOX; // for typing without stopping the game
static int opening_key = 0; // the key that has opened the box may still be held down
static bool ignore_repeats = false;

static const char* const mode_names[] = {"RACE", "CO-OP", "DEATHMATCH", "TEAM DM"}; // the last one is NET_ROOM_MODE_TEAMS

// ---- Actions ----

static void close_browser(void) {
	screen = CLOSED;
	net_lobby_close();
	close_time = MAX(SDL_GetTicks(), 1);
}

static void show_list(const char* text) {
	screen = LIST;
	snprintf(message, sizeof(message), "%s", text);
	if (!net_lobby_open()) snprintf(message, sizeof(message), "The network is not available");
}

static void open_browser(void) {
	message[0] = '\0';
	selected = first_visible = 0;
	selected_id = 0;
	if (net_get_my_id() >= 0) screen = IN_ROOM;
	else show_list("");
}

static void join(const char* address, int port, bool spectate) {
	char error[256];
	snprintf(net_config.address, sizeof(net_config.address), "%s", address);
	net_config.spectate = spectate;
	message[0] = '\0';
	if (net_game_join(port, error, sizeof(error))) screen = JOINING;
	else show_list(error);
}

static void create_room(void) {
	char error[256];
	net_config.spectate = false;
	if (net_setup_create_room(error, sizeof(error))) screen = IN_ROOM;
	else show_list(error);
}

static void select_room(int index) {
	int count = net_lobby_count();
	selected = MAX(0, MIN(index, count - 1));
	selected_id = count > 0 ? net_lobby_get(selected)->info.id : 0;
	if (selected < first_visible) first_visible = selected;
	if (selected >= first_visible + VISIBLE_ROOMS) first_visible = selected - VISIBLE_ROOMS + 1;
}

// The list changes by itself: stay on the same room.
static void follow_selected(void) {
	int index = selected;
	for (int i = 0; i < net_lobby_count(); ++i) {
		if (net_lobby_get(i)->info.id == selected_id) index = i;
	}
	select_room(index);
}

static void join_selected(bool spectate) {
	char address[64];
	if (selected >= net_lobby_count()) return;
	const net_lobby_room_type* room = net_lobby_get(selected);
	if (room->info.version != NET_PROTOCOL_VERSION) {
		snprintf(message, sizeof(message), "That room uses a different version of NetPoP");
	} else if (spectate && room->info.spectators >= room->info.max_spectators) {
		snprintf(message, sizeof(message), room->info.max_spectators == 0 ? "That room doesn't allow spectators" : "There is no room for more spectators");
	} else if (!spectate && room->info.players >= room->info.max_players && room->info.spectators >= room->info.max_spectators) {
		snprintf(message, sizeof(message), "That room is full");
	} else {
		net_lobby_get_address(room, address, sizeof(address));
		join(address, room->port, spectate);
	}
}

static void join_typed(void) {
	int port = NET_DEFAULT_PORT;
	char* colon = strrchr(typed, ':');
	if (colon != NULL) {
		*colon = '\0';
		port = atoi(colon + 1);
	}
	if (typed[0] == '\0' || port < 1 || port > 65535) show_list("That address is not valid. Example: 192.168.1.20:27015");
	else join(typed, port, false);
}

// ---- Keyboard ----

static void start_typing(int new_screen, const char* text) {
	screen = new_screen;
	snprintf(typed, sizeof(typed), "%s", text);
	last_text_input = 0;
	SDL_StartTextInput();
}

static bool is_control(int key) {
	const int controls[] = {key_left, key_right, key_up, key_down, key_jump_left, key_jump_right, key_action, key_enter, key_esc};
	for (int i = 0; i < COUNT(controls); ++i) {
		if (controls[i] == key) return true;
	}
	return false;
}

static void open_box(int new_box, int key, const char* text) {
	start_typing(screen, text);
	box = new_box;
	opening_key = key;
}

static void select_replay(int index) {
	selected_replay = MAX(0, MIN(index, net_demo_count() - 1));
	first_replay = MIN(first_replay, selected_replay);
	first_replay = MAX(first_replay, selected_replay - VISIBLE_REPLAYS + 1);
}

static void open_replays(void) {
	net_lobby_close();
	screen = REPLAYS;
	message[0] = '\0';
	delete_asked = false;
	net_demo_read_list();
	select_replay(selected_replay);
}

static void replay_key(int key) {
	bool has_any = selected_replay < net_demo_count();
	bool was_asked = delete_asked;
	if (key != 0) {
		message[0] = '\0';
		delete_asked = false;
	}
	switch (key) {
		case SDL_SCANCODE_UP:       select_replay(selected_replay - 1); break;
		case SDL_SCANCODE_DOWN:     select_replay(selected_replay + 1); break;
		case SDL_SCANCODE_PAGEUP:   select_replay(selected_replay - VISIBLE_REPLAYS); break;
		case SDL_SCANCODE_PAGEDOWN: select_replay(selected_replay + VISIBLE_REPLAYS); break;
		case SDL_SCANCODE_HOME:     select_replay(0); break;
		case SDL_SCANCODE_END:      select_replay(net_demo_count() - 1); break;
		case SDL_SCANCODE_RETURN:
			if (!has_any) break;
			return_to_replays = true;
			if (!net_demo_play(net_demo_get(selected_replay)->path, message, sizeof(message))) return_to_replays = false;
			break;
		case SDL_SCANCODE_DELETE:
			if (!has_any) break;
			if (!was_asked) {
				delete_asked = true;
				snprintf(message, sizeof(message), net_pad_is_used() ? "Press Y again to delete this replay forever" : "Press DEL again to delete this replay forever");
				break;
			}
			if (net_demo_delete(selected_replay)) open_replays();
			else snprintf(message, sizeof(message), "This replay could not be deleted");
			break;
		case SDL_SCANCODE_ESCAPE:
		case SDL_SCANCODE_F3:       close_browser(); break;
	}
}

// T: chat. Y: only for the team, or between spectators.
static bool chat_key(int key) {
	if ((key != SDL_SCANCODE_T && key != SDL_SCANCODE_Y) || net_config.dedicated || net_get_my_id() < 0 || net_is_playing_demo() || is_control(key)) return false;
	open_box(key == SDL_SCANCODE_Y && (net_has_teams() || net_is_spectator(net_get_my_id())) ? TEAM_CHAT_BOX : CHAT_BOX, key, "");
	return true;
}

static void edit_text(int key, char letter, int max_length, bool allow_spaces) {
	int length = (int)strlen(typed);
	if (key == SDL_SCANCODE_BACKSPACE) {
		if (length > 0) --length;
		while (length > 0 && ((byte)typed[length] & 0xC0) == 0x80) --length; // letters of several bytes
		typed[length] = '\0';
	} else if (letter >= ' ' && letter <= '~' && length < max_length && !(letter == ' ' && (length == 0 || !allow_spaces))) {
		typed[length] = letter;
		typed[length + 1] = '\0';
	}
}

// Returns false if it could not be saved for the next time.
static bool accept_name(void) {
	if (typed[0] == '\0') return true;
	snprintf(net_config.player_name, sizeof(net_config.player_name), "%.31s", typed);
	net_update_my_name();
	return net_game_save_config();
}

static void leave_name_screen(const char* text) {
	if (net_get_my_id() >= 0) screen = IN_ROOM;
	else show_list(text);
}

// Without a keyboard: up and down change the last letter, right adds one, and left deletes it.
static void pick_letter(int key, int max_length) {
	static const char name_letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_ ";
	static const char address_letters[] = "0123456789.:-abcdefghijklmnopqrstuvwxyz";
	const char* letters = screen == EDIT_ADDRESS ? address_letters : name_letters;
	int count = (int)strlen(letters);
	int length = (int)strlen(typed);
	if (key == SDL_SCANCODE_LEFT) {
		edit_text(SDL_SCANCODE_BACKSPACE, 0, 0, true);
	} else if (length == 0 || key == SDL_SCANCODE_RIGHT) {
		char letter = length > 0 && strchr(letters, typed[length - 1]) != NULL ? typed[length - 1] : letters[0];
		edit_text(0, letter, max_length, true);
	} else {
		const char* old = strchr(letters, typed[length - 1]);
		int index = old == NULL ? 0 : ((int)(old - letters) + (key == SDL_SCANCODE_UP ? 1 : count - 1)) % count;
		edit_text(SDL_SCANCODE_BACKSPACE, 0, 0, true);
		if (typed[0] == '\0' && letters[index] == ' ') index = key == SDL_SCANCODE_UP ? 0 : count - 2; // not the first one
		edit_text(0, letters[index], max_length, true);
	}
}

static void type_key(int key, char letter) {
	if (screen == EDIT_ROOM_NAME && (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_RETURN)) {
		if (key == SDL_SCANCODE_RETURN) net_setup_set_name(typed);
		screen = NEW_ROOM;
	} else if (key == SDL_SCANCODE_ESCAPE) {
		leave_name_screen("");
	} else if (key == SDL_SCANCODE_RETURN) {
		if (screen == EDIT_ADDRESS) {
			join_typed();
		} else {
			leave_name_screen(accept_name() ? "" : "Could not save the name in netpop.cfg");
		}
	} else {
		int max_length = screen == EDIT_NAME ? 16 : screen == EDIT_ROOM_NAME ? 30 : 63;
		if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN || key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT) pick_letter(key, max_length);
		else edit_text(key, letter, max_length, screen != EDIT_ADDRESS);
	}
}

static void list_key(int key) {
	if (key != 0) message[0] = '\0';
	switch (key) {
		case SDL_SCANCODE_UP:       select_room(selected - 1); break;
		case SDL_SCANCODE_DOWN:     select_room(selected + 1); break;
		case SDL_SCANCODE_PAGEUP:   select_room(selected - VISIBLE_ROOMS); break;
		case SDL_SCANCODE_PAGEDOWN: select_room(selected + VISIBLE_ROOMS); break;
		case SDL_SCANCODE_RETURN:   join_selected(false); break;
		case SDL_SCANCODE_W:        join_selected(true); break;
		case SDL_SCANCODE_R:        net_lobby_refresh(); break;
		case SDL_SCANCODE_C:
			net_setup_open(false);
			screen = NEW_ROOM;
			break;
		case SDL_SCANCODE_N:        start_typing(EDIT_NAME, net_config.player_name); break;
		case SDL_SCANCODE_T:
			net_config.team = (net_config.team + 1) % (NET_TEAM_BLUE + 1);
			if (!net_game_save_config()) snprintf(message, sizeof(message), "Could not save the team in netpop.cfg");
			break;
		case SDL_SCANCODE_A:        start_typing(EDIT_ADDRESS, ""); break;
		case SDL_SCANCODE_F3:       open_replays(); break;
		case SDL_SCANCODE_ESCAPE:
		case SDL_SCANCODE_F2:       close_browser(); break;
	}
}

static bool can_change_options(void) {
	return net_config.mode == NET_MODE_HOST && !net_config.dedicated;
}

static void handle_key(int key, char letter) {
	switch (screen) {
		case LIST:
			list_key(key);
			break;
		case NEW_ROOM:
			switch (net_setup_key(key)) {
				case NET_SETUP_ACCEPT:    create_room(); break;
				case NET_SETUP_BACK:      show_list(""); break;
				case NET_SETUP_TYPE_NAME: start_typing(EDIT_ROOM_NAME, net_setup_get_name()); break;
				default: break;
			}
			break;
		case OPTIONS:
			if (net_setup_key(key) != NET_SETUP_NOTHING) {
				net_setup_close();
				screen = IN_ROOM;
			}
			break;
		case EDIT_ROOM_NAME:
		case EDIT_NAME:
		case EDIT_ADDRESS:
			type_key(key, letter);
			break;
		case REPLAYS:
			replay_key(key);
			break;
		case JOINING:
			if (key == SDL_SCANCODE_ESCAPE) {
				net_game_leave_room();
				show_list("");
			}
			break;
		case IN_ROOM:
			if (chat_key(key) || net_dm_key(key)) {
				break;
			} else if (key == SDL_SCANCODE_N) {
				start_typing(EDIT_NAME, net_config.player_name);
			} else if (key == SDL_SCANCODE_L) {
				net_game_leave_room();
				show_list("");
			} else if (key == SDL_SCANCODE_O && can_change_options()) {
				net_setup_open(true);
				screen = OPTIONS;
			} else if (key == SDL_SCANCODE_RETURN) {
				net_game_play_from_lobby();
			} else if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_F2) {
				close_browser();
			}
			break;
		default:
			break;
	}
}

int net_browser_get_pad_key(int button) {
	if (!is_title || net_config.dedicated) return -1;
	switch (button) {
		case SDL_CONTROLLER_BUTTON_DPAD_UP:   return screen == CLOSED ? -1 : SDL_SCANCODE_UP;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return screen == CLOSED ? -1 : SDL_SCANCODE_DOWN;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
			return screen == CLOSED ? -1 : screen == LIST || screen == REPLAYS ? SDL_SCANCODE_PAGEUP : SDL_SCANCODE_LEFT;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
			return screen == CLOSED ? -1 : screen == LIST || screen == REPLAYS ? SDL_SCANCODE_PAGEDOWN : SDL_SCANCODE_RIGHT;
		case SDL_CONTROLLER_BUTTON_A: return screen == CLOSED ? -1 : screen == JOINING ? 0 : SDL_SCANCODE_RETURN;
		case SDL_CONTROLLER_BUTTON_B: return screen == CLOSED ? -1 : SDL_SCANCODE_ESCAPE;
	}
	bool is_x = button == SDL_CONTROLLER_BUTTON_X;
	bool is_y = button == SDL_CONTROLLER_BUTTON_Y;
	switch (screen) {
		case CLOSED:
			if (button == SDL_CONTROLLER_BUTTON_BACK) return SDL_SCANCODE_F2;
			if (is_y && !net_game_is_online()) return SDL_SCANCODE_F3;
			if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER && net_has_teams()) return SDL_SCANCODE_F7;
			return -1;
		case LIST:
			if (is_x) return SDL_SCANCODE_W;
			if (is_y) return SDL_SCANCODE_C;
			if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) return SDL_SCANCODE_T;
			if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) return SDL_SCANCODE_A;
			if (button == SDL_CONTROLLER_BUTTON_START) return SDL_SCANCODE_N;
			break;
		case NEW_ROOM:
			break;
		case IN_ROOM:
			if (is_y) return SDL_SCANCODE_L;
			if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) return SDL_SCANCODE_F7;
			if (button == SDL_CONTROLLER_BUTTON_START) return SDL_SCANCODE_RETURN;
			if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) return SDL_SCANCODE_N;
			if (is_x) return SDL_SCANCODE_O;
			break;
		case REPLAYS:
			if (is_y) return SDL_SCANCODE_DELETE;
			break;
		default:
			break;
	}
	return button == SDL_CONTROLLER_BUTTON_BACK ? SDL_SCANCODE_ESCAPE : 0;
}

static void update(void) {
	if (screen == LIST) {
		if (net_lobby_update()) follow_selected();
	} else if (screen == JOINING) {
		if (net_get_my_id() >= 0) {
			net_lobby_close();
			screen = IN_ROOM;
		} else if (!net_is_connecting()) {
			char text[160];
			snprintf(text, sizeof(text), "%s", net_get_status());
			net_game_leave_room();
			show_list(text);
		}
	} else if ((screen == IN_ROOM || screen == OPTIONS) && net_get_my_id() < 0) { // the host has closed the room
		char text[160];
		snprintf(text, sizeof(text), "%s", net_get_status());
		net_game_leave_room();
		show_list(text);
	}
}

void net_browser_open_lobby(void) {
	if (is_title && start_level < 0) screen = IN_ROOM;
	else forced_lobby = true;
}

void net_browser_logo_ended(void) {
	is_logo = false;
}

bool net_browser_has_screen(void) {
	return is_title && screen != CLOSED;
}

void net_browser_title_started(void) {
	is_title = is_logo = true;
	wants_lobby = true;
	if (forced_lobby && net_get_my_id() >= 0) screen = IN_ROOM;
	forced_lobby = false;
	if (box == NAME_BOX) box = NO_BOX;
	if (net_demo_has_started()) {
		net_game_leave_room();
		return_to_replays = true;
	}
	if (return_to_replays) {
		return_to_replays = false;
		open_replays();
	}
	if (net_config.show_rooms) {
		net_config.show_rooms = false;
		open_browser();
	}
}

bool net_browser_key(int key) {
	static Uint32 draw_time = 0;
	if (!is_title || net_config.dedicated) return false;
	if (SDL_GetTicks() - draw_time > REDRAW_MS) { // the title only draws when something moves in it
		draw_time = SDL_GetTicks();
		update_screen();
	}
	char letter = last_text_input;
	last_text_input = 0;
	if (box != NO_BOX) key = letter = 0; // these are for the box
	if (screen == CLOSED && wants_lobby && !net_config.dedicated && net_get_my_id() >= 0 && !net_is_playing_demo() && !net_race_shows_table()) {
		wants_lobby = false;
		screen = IN_ROOM;
	}
	if (screen != CLOSED) {
		if (key != 0 || letter != 0) handle_key(key & ~WITH_SHIFT, letter);
		update();
		if (screen != CLOSED && !is_logo) net_game_show_title(); // doesn't return
		return true;
	}
	if (close_time != 0) {
		if (SDL_GetTicks() - close_time > IGNORE_KEYS_MS) {
			close_time = 0;
		} else {
			if (key != 0) close_time = MAX(SDL_GetTicks(), 1);
			return true;
		}
	}
	if (box == NO_BOX && net_get_my_id() < 0 && !net_is_connecting()) net_update_tick(); // not in a room
	if (key == SDL_SCANCODE_F2) {
		open_browser();
		return true;
	}
	if (key == SDL_SCANCODE_F3 && !net_game_is_online()) {
		open_replays();
		return true;
	}
	return box != NO_BOX || chat_key(key) || net_dm_key(key);
}

// ---- Drawing ----

#define draw_line net_browser_draw_line
void net_browser_draw_line(int left, int right, int y, int align, const char* source, int color) {
	char text[160];
	net_game_copy_name(text, sizeof(text), source);
	int length = (int)strlen(text);
	while (length > 0 && get_line_width(text, length) > right - left) text[--length] = '\0';
	rect_type rect = {(short)y, (short)left, (short)(y + 10), (short)right};
	show_text_with_color(&rect, align, valign_top, text, color);
}

static void draw_paragraph(int y, int height, const char* source, int color) {
	char text[160];
	net_game_copy_name(text, sizeof(text), source);
	rect_type rect = {(short)y, 12, (short)(y + height), 308};
	show_text_with_color(&rect, halign_center, valign_top, text, color);
}

static int get_team_color(int team) {
	return team == NET_TEAM_RED ? color_12_brightred : team == NET_TEAM_BLUE ? color_9_brightblue : color_7_lightgray;
}

// How high the text of the title is. It goes at the top because the original copyright is at the bottom.
static int get_title_height(void) {
	return (net_has_teams() && !net_config.dedicated) || net_update_get_text()[0] != '\0' ? 34 : 23;
}

static void draw_title_line(void) {
	draw_line(4, 316, 2, halign_center, "NetPoP " NETPOP_VERSION " - ONLINE VERSION BY " NETPOP_AUTHOR, color_14_brightyellow);
	const char* text = net_game_is_online() ? net_get_status() : net_pad_is_used() ? "BACK: PLAY ONLINE   Y: REPLAYS"
		: net_pad_is_connected() ? "F2 OR BACK: PLAY ONLINE   F3 OR Y: REPLAYS" : "F2: PLAY ONLINE   F3: REPLAYS";
	draw_line(4, 316, 13, halign_center, text, color_15_brightwhite);
	if (net_has_teams() && !net_config.dedicated) {
		int team = net_get_team(net_get_my_id());
		char line[48];
		snprintf(line, sizeof(line), "YOUR TEAM: %s   %s: CHANGE", net_dm_get_team_name(team), net_pad_is_used() ? "LB" : "F7");
		draw_line(4, 316, 24, halign_center, line, get_team_color(team));
	} else {
		draw_line(4, 316, 24, halign_center, net_update_get_text(), color_11_brightcyan);
	}
}

static void draw_list(void) {
	char text[160];
	static const char* const master_texts[] = {
		"Local network only: no master server chosen",
		"Local network only: master server not found",
		"Asking the master server...",
		"Local network only: no answer from the master",
		"",
	};
	draw_line(8, 200, 6, halign_left, "ROOMS", color_14_brightyellow);
	snprintf(text, sizeof(text), "YOU ARE %s", net_config.player_name);
	draw_line(150, 312, 6, halign_right, text, color_7_lightgray);
	snprintf(text, sizeof(text), "%s: TEAM %s", net_pad_is_used() ? "LB" : "T", net_dm_get_team_name(net_config.team));
	draw_line(60, 150, 6, halign_left, text, get_team_color(net_config.team));
	draw_line(8, 150, 20, halign_left, "NAME", color_8_darkgray);
	draw_line(156, 236, 20, halign_left, "MODE", color_8_darkgray);
	draw_line(236, 276, 20, halign_right, "PLAY", color_8_darkgray);
	draw_line(278, 312, 20, halign_right, "PING", color_8_darkgray);
	int count = net_lobby_count();
	for (int i = 0; i < VISIBLE_ROOMS && first_visible + i < count; ++i) {
		const net_lobby_room_type* room = net_lobby_get(first_visible + i);
		int y = 32 + i * 11;
		bool is_same = room->info.version == NET_PROTOCOL_VERSION;
		int color = !is_same ? color_8_darkgray : first_visible + i == selected ? color_15_brightwhite : color_7_lightgray;
		if (first_visible + i == selected) {
			rect_type bar = {(short)(y - 1), 4, (short)(y + 9), 316};
			draw_rect_with_alpha(&bar, color_1_blue, 255);
		}
		draw_line(8, 152, y, halign_left, room->info.name, color);
		draw_line(156, 236, y, halign_left, room->info.mode <= NET_ROOM_MODE_TEAMS ? mode_names[room->info.mode] : "?", color);
		snprintf(text, sizeof(text), "%d/%d", room->info.players, room->info.max_players);
		draw_line(236, 276, y, halign_right, text, color);
		if (room->ping >= 0) snprintf(text, sizeof(text), "%d", room->ping);
		else snprintf(text, sizeof(text), "?");
		draw_line(278, 312, y, halign_right, text, color);
	}
	if (count == 0) draw_paragraph(80, 20, net_lobby_get_status() == NET_LOBBY_ASKING ? "Searching..." : net_pad_is_used() ? "There are no rooms now. Press Y to create one." : "There are no rooms now. Press C to create one.", color_7_lightgray);
	if (message[0] != '\0') {
		draw_paragraph(155, 20, message, color_12_brightred);
	} else if (selected < count) {
		const net_room_info_type* info = &net_lobby_get(selected)->info;
		static const char* const sources[] = {"", ", dedicated", ", NukemNet"};
		if (info->version != NET_PROTOCOL_VERSION) {
			snprintf(text, sizeof(text), "This room uses a different version of NetPoP");
		} else {
			snprintf(text, sizeof(text), "%s%s, %d/%d watching, levels: %s", info->playing ? "Playing" : "Waiting",
				info->source <= NET_SOURCE_NUKEMNET ? sources[info->source] : "",
				info->spectators, info->max_spectators, info->levels[0] != '\0' ? info->levels : "original");
		}
		draw_line(8, 312, 157, halign_left, text, color_11_brightcyan);
	}
	draw_line(8, 312, 168, halign_left, master_texts[net_lobby_get_status()], color_8_darkgray);
	bool is_pad = net_pad_is_used();
	draw_line(8, 312, 180, halign_left, is_pad ? "A: PLAY   X: WATCH   Y: CREATE" : "ENTER: PLAY   W: WATCH   C: CREATE   F3: REPLAYS", color_14_brightyellow);
	draw_line(8, 312, 190, halign_left, is_pad ? "RB: ADDRESS   START: YOUR NAME   B: CLOSE" : "A: ADDRESS   N: YOUR NAME   R: REFRESH   ESC: BACK", color_14_brightyellow);
}

static void draw_typing(const char* title, const char* help) {
	char text[sizeof(typed) + 1];
	draw_line(8, 312, 60, halign_center, title, color_14_brightyellow);
	snprintf(text, sizeof(text), "%s_", typed);
	draw_line(8, 312, 84, halign_center, text, color_15_brightwhite);
	draw_line(8, 312, 108, halign_center, help, color_7_lightgray);
	if (net_pad_is_used()) draw_line(8, 312, 130, halign_center, "UP, DOWN: LETTER   RIGHT: NEXT   LEFT: DELETE", color_7_lightgray);
	draw_line(8, 312, 190, halign_center, net_pad_is_used() ? "A: ACCEPT   B: CLOSE" : "ENTER: ACCEPT   ESC: BACK", color_14_brightyellow);
}

static void draw_replays(void) {
	char text[160];
	draw_line(8, 200, 6, halign_left, "REPLAYS", color_14_brightyellow);
	draw_line(8, 110, 20, halign_left, "DATE", color_8_darkgray);
	draw_line(112, 188, 20, halign_left, "MODE", color_8_darkgray);
	draw_line(190, 272, 20, halign_left, "RECORDED BY", color_8_darkgray);
	draw_line(272, 312, 20, halign_right, "TIME", color_8_darkgray);
	int count = net_demo_count();
	for (int i = first_replay; i < count && i < first_replay + VISIBLE_REPLAYS; ++i) {
		const net_demo_file_type* file = net_demo_get(i);
		int y = 32 + (i - first_replay) * 10;
		bool can_play = !file->is_demo || file->info.version == NET_PROTOCOL_VERSION;
		int color = !can_play ? color_8_darkgray : i == selected_replay ? color_15_brightwhite : color_7_lightgray;
		if (i == selected_replay) {
			rect_type bar = {(short)(y - 1), 4, (short)(y + 9), 316};
			draw_rect_with_alpha(&bar, color_1_blue, 255);
		}
		const struct tm* local = localtime(&file->date);
		text[0] = '\0';
		if (local != NULL) strftime(text, sizeof(text), "%Y-%m-%d %H:%M", local);
		draw_line(8, 110, y, halign_left, text, color);
		draw_line(112, 188, y, halign_left, !file->is_demo ? "ALONE" : file->info.mode <= NET_ROOM_MODE_TEAMS ? mode_names[file->info.mode] : "?", color);
		if (!file->is_demo) continue;
		draw_line(190, 272, y, halign_left, file->info.player, color);
		int seconds = (int)(file->info.duration / 1000);
		if (seconds > 0) snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
		else snprintf(text, sizeof(text), "?");
		draw_line(272, 312, y, halign_right, text, color);
	}
	if (count == 0) draw_paragraph(70, 40, "There are no replays yet. The matches in a room are recorded if its creator allows it. Playing alone: Ctrl+Tab to start and to stop.", color_7_lightgray);
	if (message[0] != '\0') {
		draw_paragraph(156, 20, message, color_12_brightred);
	} else if (selected_replay < count) {
		const net_demo_file_type* file = net_demo_get(selected_replay);
		const char* name = file->path;
		for (const char* c = name; *c != '\0'; ++c) {
			if (*c == '/' || *c == '\\') name = c + 1;
		}
		if (file->is_demo && file->info.version != NET_PROTOCOL_VERSION) snprintf(text, sizeof(text), "This replay was recorded with a different version of NetPoP");
		else if (file->is_demo) snprintf(text, sizeof(text), "%s", file->info.room);
		else snprintf(text, sizeof(text), "One player, recorded with Ctrl+Tab");
		draw_line(8, 312, 156, halign_left, text, color_11_brightcyan);
		draw_line(8, 312, 167, halign_left, name, color_8_darkgray);
	}
	draw_line(8, 312, 190, halign_center, net_pad_is_used() ? "A: PLAY   Y: DELETE   B: CLOSE" : "ENTER: PLAY   DEL: DELETE   ESC: BACK", color_14_brightyellow);
}

// What the main key does now.
static void draw_lobby_action(void) {
	char text[64];
	const char* key = net_pad_is_used() ? "A" : "ENTER";
	const char* action = NULL;
	if (net_race_is_asking()) {
		snprintf(text, sizeof(text), "%s AGAIN: END THIS RACE AND START ANOTHER", key);
		draw_line(8, 312, 22, halign_center, text, color_12_brightred);
		return;
	}
	if (net_config.mode == NET_MODE_HOST) action = "START THE MATCH";
	else if (net_get_race(NULL) && !net_race_have_i_finished()) action = "GO TO THE MATCH";
	if (action != NULL) snprintf(text, sizeof(text), "%s: %s", key, action);
	else snprintf(text, sizeof(text), "%s", net_host_is_dedicated() ? "THE MATCH STARTS SOON" : "THE HOST STARTS THE MATCH");
	draw_line(8, 312, 22, halign_center, text, color_15_brightwhite);
}

static void draw_room_screen(void) {
	int y = 40;
	draw_line(8, 312, 8, halign_center, net_get_status(), color_14_brightyellow);
	draw_lobby_action();
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (id != net_get_my_id() && !net_player_exists(id)) continue;
		char text[80];
		const rect_type sample = {(short)(y + 1), 90, (short)(y + 7), 96};
		if (!net_is_spectator(id)) net_game_draw_color_sample(&sample, id);
		snprintf(text, sizeof(text), "%s%s", net_game_get_name(id), id == 0 && net_host_is_dedicated() ? " (server)" : net_is_spectator(id) ? " (watching)" : "");
		draw_line(102, 300, y, halign_left, text, id == net_get_my_id() ? color_15_brightwhite : color_7_lightgray);
		net_standing_type standing;
		if (net_get_standing(id, &standing) && standing.wins > 0) {
			snprintf(text, sizeof(text), "%d %s", standing.wins, standing.wins == 1 ? "WIN" : "WINS");
			draw_line(102, 300, y, halign_right, text, color_14_brightyellow);
		}
		y += 11;
	}
	char text[80];
	const char* options = !can_change_options() ? "" : net_pad_is_used() ? "X: OPTIONS   " : "O: OPTIONS   ";
	snprintf(text, sizeof(text), net_pad_is_used() ? "%sRB: YOUR NAME   Y: LEAVE" : "%sT: CHAT   N: YOUR NAME   L: LEAVE", options);
	if (net_has_teams()) draw_line(8, 312, 178, halign_center, net_pad_is_used() ? "LB: CHANGE YOUR TEAM" : "F7: CHANGE YOUR TEAM   Y: CHAT WITH YOUR TEAM", get_team_color(net_get_team(net_get_my_id())));
	draw_line(8, 312, 190, halign_center, text, color_14_brightyellow);
}

bool net_browser_game_key(int key) {
	if (box != NO_BOX || is_paused || is_cutscene || is_ending_sequence) return false;
	if (chat_key(key)) return true;
	if (key != SDL_SCANCODE_F4 || net_config.dedicated || net_get_my_id() < 0 || net_is_playing_demo()) return false;
	open_box(NAME_BOX, key, net_config.player_name);
	return true;
}

static void type_text(const char* text) {
	int max_length = box == NAME_BOX ? 16 : NET_CHAT_SIZE - 1;
	if (opening_key != 0 && text[1] == '\0' && SDL_GetScancodeFromKey(tolower((byte)text[0])) == (SDL_Scancode)opening_key) return;
	if (typed[0] == '\0' && text[0] == ' ') return;
	if ((byte)text[0] < ' ' || strlen(typed) + strlen(text) > (size_t)max_length) return;
	strcat(typed, text); // there may be letters of several bytes
}

// Returns false if the box must stay open.
static bool accept_box(void) {
	if (box == NAME_BOX) {
		if (!accept_name()) net_game_show_message("", "COULD NOT SAVE THE NAME");
		return true;
	}
	if (net_send_chat(box == TEAM_CHAT_BOX, typed)) return true;
	net_chat_add("TOO MANY MESSAGES: WAIT A MOMENT", color_12_brightred);
	return false;
}

bool net_browser_event(const SDL_Event* event) {
	if (event->type == SDL_KEYUP && event->key.keysym.scancode == (SDL_Scancode)opening_key) opening_key = 0;
	if (event->type == SDL_KEYDOWN && ignore_repeats) { // the key that has closed the box may still be held down
		if (event->key.repeat) return true;
		ignore_repeats = false;
	}
	if (box != NO_BOX && net_get_my_id() < 0) box = NO_BOX; // the room has closed
	if (box == NO_BOX) return false;
	if (event->type == SDL_TEXTINPUT) {
		type_text(event->text.text);
		return true;
	}
	if (event->type != SDL_KEYDOWN) return false;
	int key = event->key.keysym.scancode;
	if (key == SDL_SCANCODE_F12) return false; // screenshot
	if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER || key == SDL_SCANCODE_ESCAPE) {
		if (!event->key.repeat && (key == SDL_SCANCODE_ESCAPE || accept_box())) {
			box = NO_BOX;
			ignore_repeats = true;
		}
	} else {
		edit_text(key, 0, 0, true);
	}
	return true;
}

bool net_browser_shows_name_box(void) {
	return box == NAME_BOX;
}

const char* net_browser_get_chat(bool* to_team) {
	*to_team = box == TEAM_CHAT_BOX;
	return box == CHAT_BOX || box == TEAM_CHAT_BOX ? typed : NULL;
}

bool net_browser_is_room_screen(void) {
	return is_title && screen == IN_ROOM;
}

bool net_browser_hides_chat(void) {
	return is_title && screen != CLOSED && screen != IN_ROOM;
}

void net_browser_draw_name_box(rect_type* drawn_rect) {
	char text[sizeof(typed) + 1];
	const rect_type area = {0, 40, 38, 280};
	draw_rect_with_alpha(&area, color_0_black, 208);
	draw_line(44, 276, 3, halign_center, "YOUR NAME", color_14_brightyellow);
	snprintf(text, sizeof(text), "%s_", typed);
	draw_line(44, 276, 14, halign_center, text, color_15_brightwhite);
	draw_line(44, 276, 26, halign_center, "ENTER: ACCEPT   ESC: CANCEL", color_7_lightgray);
	*drawn_rect = area;
}

bool net_browser_is_shown(void) {
	if (start_level >= 0) { // a match has started
		if (screen != CLOSED) {
			screen = CLOSED;
			net_lobby_close();
		}
		is_title = false;
	}
#ifdef USE_REPLAY
	if (recording || replaying) return false;
#endif
	return is_title;
}

void net_browser_draw(rect_type* drawn_rect) {
	*drawn_rect = screen_rect;
	if (screen == CLOSED) drawn_rect->bottom = (short)get_title_height();
	draw_rect_with_alpha(drawn_rect, color_0_black, screen == CLOSED ? 160 : 235);
	switch (screen) {
		case CLOSED:       draw_title_line(); break;
		case LIST:         draw_list(); break;
		case NEW_ROOM:
		case OPTIONS:      net_setup_draw(); break;
		case EDIT_ROOM_NAME: draw_typing("NAME OF THE ROOM", "The others will see it in the list"); break;
		case EDIT_NAME:    draw_typing("YOUR NAME", "The others will see it"); break;
		case EDIT_ADDRESS: draw_typing("ADDRESS OF THE ROOM", "For example: 192.168.1.20:27015"); break;
		case JOINING:
			draw_paragraph(80, 24, net_get_status(), color_15_brightwhite);
			draw_line(8, 312, 190, halign_center, net_pad_is_used() ? "B: CANCEL" : "ESC: CANCEL", color_14_brightyellow);
			break;
		case IN_ROOM:      draw_room_screen(); break;
		case REPLAYS:      draw_replays(); break;
	}
}
