VERSION = 1.0.0
PREFIX ?= /usr
CC ?= cc
CFLAGS ?= -O2 -g
XCFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter \
	  -DPOWERMENU_VERSION=\"$(VERSION)\"
PKGS = gtk4 x11
INC = $(shell pkg-config --cflags $(PKGS)) -Isrc
LIBS = $(shell pkg-config --libs $(PKGS)) -lm $(LDFLAGS)

BIN = phyos-powermenu
OBJ = build/powermenu.o build/icons.o build/conf.o build/info.o

# GTK-free parts, tested without a display
TESTS = tests/bin/test_conf tests/bin/test_info

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) -o $@ $(OBJ) $(LIBS)

build/%.o: src/%.c src/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(XCFLAGS) $(INC) -c -o $@ $<

tests/bin/test_conf: tests/test_conf.c src/conf.c src/conf.h
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) $(XCFLAGS) -Isrc -o $@ tests/test_conf.c src/conf.c

tests/bin/test_info: tests/test_info.c src/info.c src/info.h
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) $(XCFLAGS) -Isrc -o $@ tests/test_info.c src/info.c

test: $(TESTS)
	@for t in $(TESTS); do $$t || exit 1; done

# drives the real window under Xvfb (needs Xvfb, xdotool, xprop, imagemagick)
test-x: $(BIN)
	tests/xvfb.sh ./$(BIN)

install: $(BIN)
	install -Dm755 $(BIN) $(DESTDIR)$(PREFIX)/bin/$(BIN)
	install -Dm644 powermenu.conf.example \
		$(DESTDIR)$(PREFIX)/share/doc/$(BIN)/powermenu.conf.example

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(BIN)
	rm -rf $(DESTDIR)$(PREFIX)/share/doc/$(BIN)

clean:
	rm -rf build tests/bin tests/out $(BIN)

.PHONY: all test test-x install uninstall clean
