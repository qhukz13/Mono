# monodesk — build with: make -j2
CC      ?= gcc
PKGS    = gtk+-3.0 json-glib-1.0 x11
CFLAGS  ?= -O2 -pipe
CFLAGS  += -fcx-limited-range -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -lm -ldl
SRC     = src/main.c src/quota.c src/music.c src/notes.c src/clip.c
OBJ     = $(SRC:src/%.c=build/%.o)

build/monodesk: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)
build/%.o: src/%.c src/md.h | build
	$(CC) $(CFLAGS) -c -o $@ $<
build:
	mkdir -p build
clean:
	rm -rf build
.PHONY: clean
