# Project: SDLPoP

CC = gcc
RM = rm -f

HFILES = common.h config.h data.h proto.h types.h net/net.h net/net_cli.h net/net_game.h net/net_coop.h net/net_dm.h net/net_spec.h
OBJ = main.o data.o seg000.o seg001.o seg002.o seg003.o seg004.o seg005.o seg006.o seg007.o seg008.o seg009.o seqtbl.o replay.o options.o lighting.o screenshot.o menu.o midi.o opl3.o stb_vorbis.o net/net.o net/net_cli.o net/net_game.o net/net_coop.o net/net_dm.o net/net_spec.o
BIN = ../NetPoP

OS      := $(shell uname)

CPPFLAGS += -Wall -D_GNU_SOURCE=1
CFLAGS += -std=c99 -O2

LIBS := $(shell pkg-config --libs sdl2 SDL2_image libenet)
CFLAGS += $(shell pkg-config --cflags sdl2 SDL2_image libenet)

# On Windows, ENet needs the system networking libraries.
ifneq ($(findstring _NT,$(OS)),)
LIBS += -lws2_32 -lwinmm
endif

ifeq ($(OS),Darwin)
CPPFLAGS += -D_THREAD_SAFE -DOSX
endif

all: $(BIN)

clean:
	$(RM) $(OBJ) $(BIN)

install:
	./install.sh

uninstall:
	./uninstall.sh

$(BIN): $(OBJ)
	$(CC) $(LDFLAGS) $(OBJ) -o $@ $(LIBS) -lm

%.o: %.c $(HFILES)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -c $< -o $@

.PHONY: all clean

