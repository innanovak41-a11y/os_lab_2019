CC = gcc
CFLAGS = -Wall -Wextra -D_FILE_OFFSET_BITS=64
LDFLAGS = $(shell pkg-config --cflags --libs fuse3) -lsqlite3 -lcurl

all: hybridfs

hybridfs: src/hybridfs.c
	$(CC) $(CFLAGS) -o hybridfs src/hybridfs.c $(LDFLAGS)

clean:
	rm -f hybridfs

.PHONY: all clean