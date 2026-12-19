# MONO 2.0 design preview (isolated from the production monodesk build). Build: make -j2
CC      ?= gcc
PKGS    = gtk+-3.0 json-glib-1.0
CFLAGS  ?= -O2 -pipe
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -lm
SRC     = main.c data.c draw.c pop.c concept_a.c concept_b.c concept_c.c
OBJ     = $(SRC:%.c=build/%.o)

build/mono2-preview: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)
build/%.o: %.c m2.h | build
	$(CC) $(CFLAGS) -c -o $@ $<
build:
	mkdir -p build
clean:
	rm -rf build
.PHONY: clean
