CXX := g++
TARGET := bin/srVR
SOURCES := \
	src/main.cpp \
	src/server.cpp \
	src/net/config.cpp \
	src/http/http.cpp \
	src/core/span.cpp \
	src/mem/pool.cpp
COMMON_FLAGS := -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -pedantic -Iinclude
DEBUG_FLAGS := $(COMMON_FLAGS) -g -fsanitize=address,undefined
RELEASE_FLAGS := $(COMMON_FLAGS) -O3 -DNDEBUG
DEBUG_OBJECTS := $(patsubst src/%.cpp,build/debug/%.o,$(SOURCES))
RELEASE_OBJECTS := $(patsubst src/%.cpp,build/release/%.o,$(SOURCES))
OBJECTS := $(DEBUG_OBJECTS) $(RELEASE_OBJECTS)

.PHONY: all debug release clean

all: debug

debug: $(DEBUG_OBJECTS)
	mkdir -p bin
	$(CXX) $(DEBUG_FLAGS) $(DEBUG_OBJECTS) -o $(TARGET)

release: $(RELEASE_OBJECTS)
	mkdir -p bin
	$(CXX) $(RELEASE_FLAGS) $(RELEASE_OBJECTS) -o $(TARGET)

build/debug/%.o: src/%.cpp
	mkdir -p $(dir $@)
	$(CXX) $(DEBUG_FLAGS) -MMD -MP -c $< -o $@

build/release/%.o: src/%.cpp
	mkdir -p $(dir $@)
	$(CXX) $(RELEASE_FLAGS) -MMD -MP -c $< -o $@

clean:
	rm -rf build bin

-include $(OBJECTS:.o=.d)