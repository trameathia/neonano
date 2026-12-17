# neonano build
PREFIX  ?= /usr/local
CC      ?= cc
LUA_PKG ?= $(shell for p in lua5.4 lua-5.4 lua54 lua; do pkg-config --exists $$p 2>/dev/null && echo $$p && break; done)
LUA_CFLAGS ?= $(shell pkg-config --cflags $(LUA_PKG) 2>/dev/null)
LUA_LIBS   ?= $(shell pkg-config --libs $(LUA_PKG) 2>/dev/null || echo -llua)
UV_CFLAGS  ?= $(shell pkg-config --cflags libuv 2>/dev/null)
UV_LIBS    ?= $(shell pkg-config --libs libuv 2>/dev/null || echo -luv)
CFLAGS  ?= -O2 -g
NN_CFLAGS = -std=c11 -Wall -Wextra -Wno-unused-parameter $(LUA_CFLAGS) $(UV_CFLAGS) $(CFLAGS)
NN_LIBS   = $(LUA_LIBS) $(UV_LIBS) -lm $(LDLIBS)

SRC = src/editor.c src/term.c src/buffer.c src/syntax.c src/lua_api.c src/jobs.c src/platform.c src/runtime_gen.c
OBJ = $(SRC:.c=.o)
RUNTIME = $(wildcard runtime/*.lua)

all: neonano

neonano: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(NN_LIBS)

src/%.o: src/%.c src/nn.h
	$(CC) $(NN_CFLAGS) -c -o $@ $<

tools/embed: tools/embed.c
	$(CC) -O2 -o $@ $<

src/runtime_gen.c: tools/embed $(RUNTIME)
	./tools/embed $(RUNTIME) > $@

src/runtime_gen.o: src/runtime_gen.c
	$(CC) -O0 -c -o $@ $<

install: neonano
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 neonano $(DESTDIR)$(PREFIX)/bin/neonano
	ln -sf neonano $(DESTDIR)$(PREFIX)/bin/nn

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/neonano $(DESTDIR)$(PREFIX)/bin/nn

clean:
	rm -f $(OBJ) neonano tools/embed src/runtime_gen.c

.PHONY: all install uninstall clean
