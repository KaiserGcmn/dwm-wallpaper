# make, then: sudo make install
# dwm-wallpaper starts /usr/local/bin/xwinwrap, so the place is fixed.
CFLAGS ?= -O2 -Wall -Wextra
BIN     = $(DESTDIR)/usr/local/bin
COMP    = $(DESTDIR)/usr/local/share/bash-completion/completions

xwinwrap/xwinwrap: xwinwrap/xwinwrap.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< -lX11 -lXext -lXrender

install: xwinwrap/xwinwrap
	install -D -m 755 xwinwrap/xwinwrap $(BIN)/xwinwrap
	install -D -m 755 dwm-wallpaper $(BIN)/dwm-wallpaper
	install -D -m 644 completion.bash $(COMP)/dwm-wallpaper

uninstall:
	rm -f $(BIN)/xwinwrap $(BIN)/dwm-wallpaper $(COMP)/dwm-wallpaper

clean:
	rm -f xwinwrap/xwinwrap

.PHONY: install uninstall clean
