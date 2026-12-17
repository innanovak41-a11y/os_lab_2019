CC = gcc
CFLAGS = -Wall -Wextra -D_FILE_OFFSET_BITS=64
LDFLAGS = $(shell pkg-config --cflags --libs fuse3) -lsqlite3

all: sqlitefs

sqlitefs: src/sqlitefs.c
	$(CC) $(CFLAGS) -o sqlitefs src/sqlitefs.c $(LDFLAGS)

clean:
	rm -f sqlitefs

.PHONY: all clean