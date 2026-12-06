CXX := g++
TARGET := bin/srVR
SOURCES := src/main.cpp src/server.cpp src/arena.cpp
COMMON_FLAGS := -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -pedantic -Iinclude
DEBUG_FLAGS := $(COMMON_FLAGS) -g -fsanitize=address,undefined
RELEASE_FLAGS := $(COMMON_FLAGS) -O3 -DNDEBUG

.PHONY: all debug release clean test

all: debug

debug:
	mkdir -p bin
	$(CXX) $(DEBUG_FLAGS) $(SOURCES) -o $(TARGET)

release:
	mkdir -p bin
	$(CXX) $(RELEASE_FLAGS) $(SOURCES) -o $(TARGET)

test: debug
	./tests/smoke.sh

clean:
	rm -rf build bin