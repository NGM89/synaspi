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
