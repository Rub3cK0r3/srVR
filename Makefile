CC ?= cc
TARGET := bin/srVR
SOURCES := src/main.c src/server.c src/arena.c
COMMON_FLAGS := -std=c2x -Wall -Wextra -Werror -pedantic -Iinclude
DEBUG_FLAGS := $(COMMON_FLAGS) -g -fsanitize=address,undefined
RELEASE_FLAGS := $(COMMON_FLAGS) -O3 -DNDEBUG

.PHONY: all debug release clean test

all: debug

debug:
	mkdir -p bin
	$(CC) $(DEBUG_FLAGS) $(SOURCES) -o $(TARGET)

release:
	mkdir -p bin
	$(CC) $(RELEASE_FLAGS) $(SOURCES) -o $(TARGET)

test: debug
	./tests/smoke.sh

clean:
	rm -rf build bin