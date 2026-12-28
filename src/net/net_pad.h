/*
NetPoP: gamepad in the online screens, in the table of points and in the replays.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_PAD_H
#define NET_PAD_H

#include <stdbool.h>
#include <SDL2/SDL.h>

// Returns true if the event was used here, so the game must ignore it.
bool net_pad_event(const SDL_Event* event);
// Called all the time: a direction that is held down goes on in the lists.
void net_pad_update(void);

// ---- Buttons that move the Prince ----

typedef enum net_pad_action_type {
	PAD_UP,
	PAD_DOWN,
	PAD_JUMP_LEFT,
	PAD_JUMP_RIGHT,
	PAD_ACTION, // like Shift
	PAD_ACTION_2,
	PAD_ACTION_3,
	PAD_ACTION_COUNT
} net_pad_action_type;

// Each one is 0 = no button, SDL_CONTROLLER_BUTTON_* + 1, or one of the triggers.
extern int net_pad_buttons[PAD_ACTION_COUNT];

void net_pad_set_default_buttons(void);
// If another action had this button, it gets the old one of this action.
void net_pad_set_button(int action, int button);
const char* net_pad_get_button_name(int button);
// The last button that can be chosen for an action and has been pressed since the previous call, 0 if none, or -1 for Start and Back.
int net_pad_take_pressed(void);

// "key_state": KEYSTATE_HELD, and maybe KEYSTATE_HELD_NEW.
bool net_pad_is_held(int action, int key_state);
void net_pad_input_was_read(void); // a frame of the game has used the buttons
void net_pad_forget_buttons(void); // until they are pressed again

// ----

bool net_pad_is_connected(void);
// The last thing that was pressed is on the gamepad: the screens show its buttons.
bool net_pad_is_used(void);

#endif
