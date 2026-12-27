CC ?= cc
GTK_CFLAGS ?= $(shell pkg-config --cflags gtk+-3.0 gio-2.0 gmodule-2.0 libwnck-3.0 libsoup-3.0)
GTK_LIBS ?= $(shell pkg-config --libs gtk+-3.0 gio-2.0 gmodule-2.0 libwnck-3.0 libsoup-3.0)

libwintc-nuclear.so: nuclear-toolbar.c projectm-preview.c projectm-preview.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) -Wall -Wextra -Werror -fPIC -shared $(LDFLAGS) -Wl,--no-undefined -o $@ $(filter %.c,$^) $(GTK_LIBS)
