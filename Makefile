CC      := gcc
CFLAGS  := -O1 -g -Wall -Wno-unused -D_GNU_SOURCE -DDBGIMPORT -Isrc -Iinc
LDFLAGS := -Wl,-z,noexecstack -lcrypto -lpthread -lgpiod
SRC     := $(wildcard src/*.c src/pe/*.c src/winapi/*.c src/winapi/*/*.c src/umdf/*.c) tools/probe.c tools/storage.c
OBJ     := $(SRC:%.c=build/%.o)

build/probe: $(OBJ)
	$(CC) -o $@ $^ $(LDFLAGS)

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -rf build
.PHONY: clean

# Installazione di sistema (usata dal PKGBUILD): make DESTDIR=... PREFIX=/usr install
# Le DLL del driver Windows NON fanno parte del progetto: vanno messe in
# $(PREFIX)/lib/synaspi/driver (il PKGBUILD le estrae dal pacchetto del Microsoft Update Catalog).
PREFIX  ?= /usr
LIBDIR  := $(PREFIX)/lib/synaspi
install: build/probe
	install -Dm755 build/probe $(DESTDIR)$(LIBDIR)/synaspi-backend
	install -Dm755 tools/synaspi-fprintd.py $(DESTDIR)$(LIBDIR)/synaspi-fprintd.py
	install -Dm755 tools/hw-setup.sh $(DESTDIR)$(LIBDIR)/hw-setup.sh
	install -Dm755 tools/synaspi-pair $(DESTDIR)$(PREFIX)/bin/synaspi-pair
	install -Dm644 dist/synaspi-fprintd.service $(DESTDIR)$(PREFIX)/lib/systemd/system/synaspi-fprintd.service
	install -Dm644 dist/synaspi.sysusers $(DESTDIR)$(PREFIX)/lib/sysusers.d/synaspi.conf
	install -Dm644 dist/synaspi.tmpfiles $(DESTDIR)$(PREFIX)/lib/tmpfiles.d/synaspi.conf
	install -Dm644 dist/synaspi.conf $(DESTDIR)/etc/synaspi.conf
	install -dm755 $(DESTDIR)$(LIBDIR)/driver
.PHONY: install
