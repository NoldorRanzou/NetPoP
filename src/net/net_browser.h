/*
NetPoP: room list on the title screen (F2).
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_BROWSER_H
#define NET_BROWSER_H

// Called when the title starts.
void net_browser_title_started(void);
// The title is about to show something that is not its logo. While a screen is open, it goes back to the logo.
void net_browser_logo_ended(void);
// One of the screens of the list of rooms is open on the title.
bool net_browser_has_screen(void);

// Shows the players of the room: now, or when the title starts.
void net_browser_open_lobby(void);

// For the screens of other files. Shortens the text until it fits.
void net_browser_draw_line(int left, int right, int y, int align, const char* source, int color);

// Called on the title screen every time the keyboard is read. Returns true if the game must ignore the key.
bool net_browser_key(int key);

// The list, or a line that tells how to open it.
bool net_browser_is_shown(void);
void net_browser_draw(rect_type* drawn_rect);

// While playing: F4 changes the name, T and Y open the chat, without stopping the game. Returns true if the key was used.
bool net_browser_game_key(int key);
// While something is being typed, the keyboard doesn't move the Prince. Returns true if the event was used.
bool net_browser_event(const SDL_Event* event);
bool net_browser_shows_name_box(void);
void net_browser_draw_name_box(rect_type* drawn_rect);
// The chat message that is being typed, or NULL.
const char* net_browser_get_chat(bool* to_team);
bool net_browser_is_room_screen(void);
// On the title: the key for a button of the gamepad (SDL_CONTROLLER_BUTTON_...), 0 if it does nothing, or -1 if it is for the game.
int net_browser_get_pad_key(int button);
bool net_browser_hides_chat(void);

#endif
