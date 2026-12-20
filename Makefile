# For Linux, and macOS (not tested yet). On Windows, use dice.sln (see CLAUDE.md).
#
# Needs g++ 13 or newer (std::format), SDL 3, OpenGL and X11, e.g. on Ubuntu:
#   sudo apt install g++ make pkg-config libsdl3-dev libgl-dev libxi-dev
#
#   make -j$(nproc)
#   build/linux/dice pong -window

BUILD := build/$(shell uname -s | tr A-Z a-z)
BIN := $(BUILD)/dice

# -ffp-contract=off: no fused multiply-add, so that the results are the same on all processors
SRC := $(wildcard *.cpp chips/*.cpp games/*.cpp ui/*.cpp extern/imgui/*.cpp) extern/glew/src/glew.c $(wildcard extern/manymouse/*.c)
OBJ := $(SRC:%=$(BUILD)/%.o)

CXXFLAGS ?= -O2
CFLAGS ?= -O2
SDL_CFLAGS ?= $(shell pkg-config --cflags sdl3)
SDL_LIBS ?= $(shell pkg-config --libs sdl3)
INCLUDES := -Iextern -Iextern/glew/include $(SDL_CFLAGS)
DEFINES := -DGLEW_STATIC
LIBS := $(SDL_LIBS)

ifeq ($(shell uname -s),Darwin)
LIBS += -framework OpenGL -framework Cocoa -framework Carbon -framework IOKit
else
LIBS += -lGL -lX11 -ldl -pthread
endif

all: $(BIN)

$(BIN): $(OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.cpp.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) -std=gnu++20 -ffp-contract=off -pthread -MMD -MP $(DEFINES) $(INCLUDES) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.c.o: %.c
	@mkdir -p $(@D)
	$(CC) -MMD -MP $(DEFINES) $(INCLUDES) $(CFLAGS) -c $< -o $@

# Application bundle for macOS
osx: $(BIN)
	mkdir -p $(BUILD)/dice.app/Contents/MacOS $(BUILD)/dice.app/Contents/Resources
	cp $(BIN) $(BUILD)/dice.app/Contents/MacOS
	cp ui/Info.plist $(BUILD)/dice.app/Contents/Info.plist
	cp ui/icon.icns $(BUILD)/dice.app/Contents/Resources/dice.icns

clean:
	$(RM) -r $(BUILD)

-include $(OBJ:.o=.d)

.PHONY: all osx clean
