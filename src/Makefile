# Project: NetPoP (based on SDLPoP)

CC = gcc
RM = rm -f

HFILES = common.h config.h data.h proto.h types.h net/net.h net/net_cli.h net/net_game.h net/net_coop.h net/net_dm.h net/net_spec.h net/net_rooms.h net/net_lobby.h net/net_browser.h net/net_chat.h net/net_update.h net/net_record.h net/net_demo.h net/net_race.h net/net_setup.h net/net_pad.h net/net_sound.h net/net_ban.h net/net_vote.h
OBJ = main.o data.o seg000.o seg001.o seg002.o seg003.o seg004.o seg005.o seg006.o seg007.o seg008.o seg009.o seqtbl.o replay.o options.o lighting.o screenshot.o menu.o midi.o opl3.o stb_vorbis.o net/net.o net/net_cli.o net/net_game.o net/net_coop.o net/net_dm.o net/net_spec.o net/net_rooms.o net/net_lobby.o net/net_browser.o net/net_chat.o net/net_update.o net/net_record.o net/net_demo.o net/net_race.o net/net_setup.o net/net_pad.o net/net_sound.o net/net_ban.o net/net_vote.o
BIN = ../NetPoP
# The same program, but it is a console application and starts as a dedicated server.
SERVER_BIN = ../NetPoP-Server
# The list of rooms. It doesn't need anything from the game.
MASTER_BIN = ../NetPoP-Master
MASTER_OBJ = master/master.o net/net_rooms.o
MASTER_LIBS = -lenet
SERVER_OBJ = main_server.o $(filter-out main.o,$(OBJ))

OS      := $(shell uname)

CPPFLAGS += -Wall -D_GNU_SOURCE=1
CFLAGS += -std=c99 -O2

LIBS := $(shell pkg-config --libs sdl2 SDL2_image libenet)
CFLAGS += $(shell pkg-config --cflags sdl2 SDL2_image libenet)

# On Windows, ENet needs the system networking libraries.
ifneq ($(findstring _NT,$(OS)),)
LIBS += -lws2_32 -lwinmm -lwinhttp -lbcrypt
ICON = icon.o # the icon of the .exe files
SERVER_LDFLAGS = -mconsole
MASTER_LIBS = -static -lenet -lws2_32 -lwinmm
endif

ifeq ($(OS),Darwin)
CPPFLAGS += -D_THREAD_SAFE -DOSX
endif

all: $(BIN) $(SERVER_BIN) $(MASTER_BIN)

clean:
	$(RM) $(OBJ) $(ICON) main_server.o master/master.o $(BIN) $(SERVER_BIN) $(MASTER_BIN)

install:
	./install.sh

uninstall:
	./uninstall.sh

$(BIN): $(OBJ) $(ICON)
	$(CC) $(LDFLAGS) $(OBJ) $(ICON) -o $@ $(LIBS) -lm

$(SERVER_BIN): $(SERVER_OBJ) $(ICON)
	$(CC) $(LDFLAGS) $(SERVER_OBJ) $(ICON) -o $@ $(LIBS) $(SERVER_LDFLAGS) -lm

$(MASTER_BIN): $(MASTER_OBJ) $(ICON)
	$(CC) $(LDFLAGS) $(MASTER_OBJ) $(ICON) -o $@ $(MASTER_LIBS)

icon.o: icon.rc icon.ico
	windres $< -o $@

main_server.o: main.c $(HFILES)
	$(CC) $(CPPFLAGS) -DNETPOP_SERVER $(CFLAGS) $(LDFLAGS) -c $< -o $@

%.o: %.c $(HFILES)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -c $< -o $@

.PHONY: all clean

