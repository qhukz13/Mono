# monodesk — build with: make -j2
CC      ?= gcc
PKGS    = gtk+-3.0 json-glib-1.0 x11
CFLAGS  ?= -O2 -pipe
CFLAGS  += -fcx-limited-range -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -lm -ldl
SRC     = src/main.c src/quota.c src/music.c src/notes.c src/clip.c src/ui.c src/data.c src/github.c src/agents.c src/board.c src/cc.c
OBJ     = $(SRC:src/%.c=build/%.o)

all: build/monodesk build/monodesk-hook
build/monodesk: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)
build/monodesk-hook: src/hook.c | build
	$(CC) -O2 -Wall -Wextra -o $@ src/hook.c
build/%.o: src/%.c src/md.h src/ui.h src/data.h | build
	$(CC) $(CFLAGS) -c -o $@ $<
build:
	mkdir -p build
clean:
	rm -rf build
.PHONY: clean all
