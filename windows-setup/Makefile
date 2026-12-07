# Waveline Setup (Windows) - cross-compiled with MinGW-w64
CXX     ?= x86_64-w64-mingw32-g++-posix
WINDRES ?= x86_64-w64-mingw32-windres
ifeq ($(origin CXX),default)
CXX := x86_64-w64-mingw32-g++-posix
endif

BUILD := build
OUT   := $(BUILD)/Waveline-Setup.exe
SRCS  := src/main.cpp src/core.cpp third_party/qrcodegen.cpp
OBJS  := $(patsubst %.cpp,$(BUILD)/%.o,$(SRCS)) $(BUILD)/app.res.o

CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Wno-cast-function-type -municode -DUNICODE -D_UNICODE \
            -DWINVER=0x0601 -D_WIN32_WINNT=0x0601 -Ithird_party -Isrc -I$(BUILD)/gen
LDFLAGS  := -static -static-libgcc -static-libstdc++ -municode -mwindows -s
LIBS     := -lwinhttp -lws2_32 -liphlpapi -lbcrypt -lshell32 -lcomdlg32 -lgdi32 -lmsimg32 -lole32 -luser32 -ladvapi32

.PHONY: all clean FORCE
all: $(OUT)

# Optional built-in Client ID (public, not a secret), shared with the 3DS build.
SPOTIFY_CLIENT_ID ?=
CONFIG_H := $(BUILD)/gen/setupconfig.h
$(CONFIG_H): FORCE
	@mkdir -p $(dir $@)
	@printf '#pragma once\n#define S3DS_DEFAULT_CLIENT_ID "%s"\n' '$(SPOTIFY_CLIENT_ID)' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi
$(BUILD)/src/main.o: $(CONFIG_H)

$(OUT): $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LIBS)
	@echo "Built $@"

$(BUILD)/%.o: %.cpp src/core.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/app.res.o: src/app.rc src/app.ico src/app.manifest
	@mkdir -p $(BUILD)
	$(WINDRES) -I src -O coff $< $@

clean:
	rm -rf $(BUILD)
