CC=gcc
CFLAGS=-I. -Wall
LIBS=-lpthread

all: server client

server: server.c common.c
	$(CC) $(CFLAGS) server.c common.c -o server $(LIBS)

client: client.c common.c
	$(CC) $(CFLAGS) client.c common.c -o client $(LIBS)

clean:
	rm -f server client