/*
NetPoP: gamepad in the online screens, in the table of points and in the replays.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The buttons become the keys that do the same there. In the rest of the game they work as always (seg009.c).
*/
#include "../common.h"
#include "net_pad.h"
#include "net.h"
#include "net_browser.h"

extern int last_key_scancode; // seg009.c

#define STICK_PUSHED 20000
#define STICK_RELEASED 12000
#define FIRST_REPEAT_MS 400
#define REPEAT_MS 90
#define NO_BUTTON (-1)

static bool is_used = false;
static int held_direction = NO_BUTTON; // a SDL_CONTROLLER_BUTTON_DPAD_...
static Uint32 repeat_time = 0;
static int stick_direction = NO_BUTTON;

// Returns the key for this button, 0 if it does nothing here, or -1 if it is for the game.
static int get_key(int button) {
	if (start_level < 0) return net_browser_get_pad_key(button);
	if (net_get_my_id() < 0 || is_paused) return -1;
	if (net_is_playing_demo()) {
		switch (button) {
			case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     return SDL_SCANCODE_LEFT;
			case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    return SDL_SCANCODE_RIGHT;
			case SDL_CONTROLLER_BUTTON_DPAD_UP:       return SDL_SCANCODE_UP;
			case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     return SDL_SCANCODE_DOWN;
			case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  return SDL_SCANCODE_S;
			case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return SDL_SCANCODE_F;
			case SDL_CONTROLLER_BUTTON_A:
			case SDL_CONTROLLER_BUTTON_START:         return SDL_SCANCODE_SPACE;
			case SDL_CONTROLLER_BUTTON_Y:             return SDL_SCANCODE_C;
			case SDL_CONTROLLER_BUTTON_X:             return SDL_SCANCODE_H;
			case SDL_CONTROLLER_BUTTON_B:             return SDL_SCANCODE_ESCAPE;
			default:                                  return 0;
		}
	}
	if (net_is_spectator(net_get_my_id())) {
		switch (button) {
			case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  return SDL_SCANCODE_LEFT;
			case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return SDL_SCANCODE_RIGHT;
			case SDL_CONTROLLER_BUTTON_Y:          return SDL_SCANCODE_F8;
			case SDL_CONTROLLER_BUTTON_START:      return -1; // menu
			default:                               return 0;
		}
	}
	return -1;
}

static bool press(int button) {
	// While it is held down, like Tab.
	if (button == SDL_CONTROLLER_BUTTON_BACK && start_level >= 0 && net_get_my_id() >= 0 && !is_paused) {
		key_states[SDL_SCANCODE_TAB] |= KEYSTATE_HELD;
		return true;
	}
	int key = get_key(button);
	if (key < 0) return false;
	if (key != 0) last_key_scancode = key;
	return true;
}

static void hold(int direction) {
	held_direction = direction;
	repeat_time = SDL_GetTicks() + FIRST_REPEAT_MS;
}

static void move_stick(int axis, int value) {
	bool is_x = axis == SDL_CONTROLLER_AXIS_LEFTX;
	if (!is_x && axis != SDL_CONTROLLER_AXIS_LEFTY) return;
	int negative = is_x ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_UP;
	int positive = is_x ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_DOWN;
	if (stick_direction == NO_BUTTON) {
		if (abs(value) < STICK_PUSHED) return;
		is_used = true;
		stick_direction = value < 0 ? negative : positive;
		if (press(stick_direction)) hold(stick_direction);
	} else if ((stick_direction == negative || stick_direction == positive) && abs(value) < STICK_RELEASED) {
		if (held_direction == stick_direction) held_direction = NO_BUTTON;
		stick_direction = NO_BUTTON;
	}
}

bool net_pad_event(const SDL_Event* event) {
	switch (event->type) {
		case SDL_KEYDOWN:
			is_used = false;
			return false;
		case SDL_CONTROLLERDEVICEREMOVED:
			is_used = false;
			held_direction = stick_direction = NO_BUTTON;
			key_states[SDL_SCANCODE_TAB] &= ~KEYSTATE_HELD;
			return false;
		case SDL_CONTROLLERAXISMOTION:
			move_stick(event->caxis.axis, event->caxis.value);
			return false; // the game needs to know where the stick is
		case SDL_CONTROLLERBUTTONDOWN: {
			int button = event->cbutton.button;
			is_used = true;
			if (!press(button)) return false;
			if (button >= SDL_CONTROLLER_BUTTON_DPAD_UP && button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) hold(button);
			return true;
		}
		case SDL_CONTROLLERBUTTONUP:
			if (event->cbutton.button == held_direction) held_direction = NO_BUTTON;
			if (event->cbutton.button == SDL_CONTROLLER_BUTTON_BACK) key_states[SDL_SCANCODE_TAB] &= ~KEYSTATE_HELD;
			return false; // it may have been pressed before, in the game
		default:
			return false;
	}
}

void net_pad_update(void) {
	if (held_direction == NO_BUTTON) return;
	if (start_level >= 0) { // only in the lists
		held_direction = NO_BUTTON;
		return;
	}
	if ((Sint32)(SDL_GetTicks() - repeat_time) < 0) return;
	repeat_time = SDL_GetTicks() + REPEAT_MS;
	press(held_direction);
}

bool net_pad_is_connected(void) {
	for (int i = 0; i < SDL_NumJoysticks(); ++i) {
		if (SDL_IsGameController(i)) return true;
	}
	return false;
}

bool net_pad_is_used(void) {
	return is_used;
}
