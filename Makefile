TARGET_EXEC:=zelda3
SRCS:=$(wildcard src/*.c snes/*.c hd2d/*.c) third_party/gl_core/gl_core_3_1.c third_party/opus-1.3.1-stripped/opus_decoder_amalgam.c
CXXSRCS:=$(wildcard hd2d/*.cpp)
OBJS:=$(SRCS:%.c=%.o) $(CXXSRCS:%.cpp=%.o)
PYTHON:=/usr/bin/env python3
CFLAGS:=$(if $(CFLAGS),$(CFLAGS),-O2 -Werror) -I .
CFLAGS:=${CFLAGS} $(shell sdl2-config --cflags) -DSYSTEM_VOLUME_MIXER_AVAILABLE=0

ifeq (${OS},Windows_NT)
    WINDRES:=windres
    RES:=zelda3.res
    CFLAGS:=${CFLAGS} -D_USE_MATH_DEFINES
    SDLFLAGS:=-Wl,-Bstatic $(shell sdl2-config --static-libs)
else
    SDLFLAGS:=$(shell sdl2-config --libs) -lm -pthread
endif

.PHONY: all clean clean_obj clean_gen test-terrain

all: $(TARGET_EXEC) zelda3_assets.dat
$(TARGET_EXEC): $(OBJS) $(RES)
	$(CXX) $^ -o $@ $(LDFLAGS) $(SDLFLAGS)
%.o : %.cpp
	$(CXX) -std=c++17 -c $(CFLAGS) $< -o $@
%.o : %.c
	$(CC) -c $(CFLAGS) $< -o $@

$(RES): src/platform/win32/zelda3.rc
	@echo "Generating Windows resources"
	@$(WINDRES) $< -O coff -o $@

zelda3_assets.dat:
	@echo "Extracting game resources"
	$(PYTHON) assets/restool.py --extract-from-rom

clean: clean_obj clean_gen
clean_obj:
	@$(RM) $(OBJS) $(TARGET_EXEC) tests/hyrule-test tests/main-under-test.o tests/test-app.o tests/terrain-test.out tests/terrain-heights.out tests/perf-render
clean_gen:
	@$(RM) $(RES) zelda3_assets.dat assets/zelda3_assets.dat assets/*.txt tables/*.png assets/sprites/*.png assets/*.yaml
	@rm -rf assets/__pycache__ assets/dungeon assets/img assets/overworld assets/sound
# Everything that shares the HD-2D headers
# A changed header rebuilds everything that may use it.
$(OBJS): $(wildcard hd2d/*.h src/*.h snes/*.h)

# Direct desktop regression entry point. The scene fixture and shader need no game data.
.PHONY: test-rom-free
test-rom-free: tests/hyrule-test zelda3
	python3 tests/run.py ./tests/hyrule-test ./zelda3

OBJCOPY ?= objcopy
tests/main-under-test.o: src/main.o Makefile
	$(OBJCOPY) --redefine-sym main=ZeldaDesktopMain $< $@

tests/test-app.o: tests/test-app.cpp $(wildcard tests/*.inc) $(wildcard hd2d/*.h src/*.h snes/*.h)
	$(CXX) -std=c++17 -c $(CFLAGS) $< -o $@

HARNESS_WRAP = -Wl,--wrap=Hd2dScene_Capture -Wl,--wrap=Hd2dStage_Capture -Wl,--wrap=SDL_GL_GetAttribute -Wl,--wrap=realloc \
	  -Wl,--wrap=Hd2dScene_SetView -Wl,--wrap=Hd2dScene_Ahead -Wl,--wrap=Hd2dScene_CaptureAhead \
	  -Wl,--wrap=SDL_GameControllerFromInstanceID -Wl,--wrap=SDL_GameControllerGetAttached \
	  -Wl,--wrap=SDL_GameControllerHasAxis -Wl,--wrap=SDL_GameControllerGetAxis \
	  -Wl,--wrap=Module_MainRouting -Wl,--wrap=Interrupt_NMI -Wl,--wrap=PpuBeginDrawing -Wl,--wrap=ppu_runLine \
	  -Wl,--wrap=Overworld_DecompressAndDrawAllQuadrants -Wl,--wrap=Overworld_DecompressAndDrawOneQuadrant \
	  -Wl,--wrap=Dungeon_LoadRoom -Wl,--wrap=Dungeon_LoadAttributeTable \
	  -Wl,--wrap=DecodeAnimatedSpriteTile_variable -Wl,--wrap=Overworld_LoadOverlays2 \
	  -Wl,--wrap=InitializeTilesets -Wl,--wrap=Overworld_LoadPalettes \
	  -Wl,--wrap=DecompressAnimatedOverworldTiles -Wl,--wrap=OverworldLoadScreensPaletteSet \
	  -Wl,--wrap=Intro_InitializeMemory_darken -Wl,--wrap=Overworld_LoadAllPalettes -Wl,--wrap=LoadOverworldSongs \
	  -Wl,--wrap=Palette_SpecialOw -Wl,--wrap=Sprite_OverworldReloadAll_justLoad_Seamless \
	  -Wl,--wrap=Gfx_SpritesLoaded -Wl,--wrap=Gfx_SpriteColoursLoaded -Wl,--wrap=Sprite_ListOfArea

tests/hyrule-test: tests/test-app.o tests/main-under-test.o $(filter-out src/main.o,$(OBJS))
	$(CXX) $^ -o $@ $(LDFLAGS) $(HARNESS_WRAP) $(SDLFLAGS)

# ROM-free terrain checks. Use production mesh builders without the game entry point.
test-terrain: tests/terrain-test.out tests/terrain-heights.out
	./tests/terrain-test.out
	./tests/terrain-heights.out

tests/terrain-test.out: tests/terrain-test.cpp hd2d/terrain.o hd2d/rooms.o hd2d/towers.o hd2d/grove.o hd2d/pipes.o
	$(CXX) -std=c++17 $(CFLAGS) $^ -o $@ $(LDFLAGS)

tests/terrain-heights.out: tests/terrain-heights.cpp hd2d/terrain.o hd2d/rooms.o hd2d/towers.o hd2d/grove.o hd2d/pipes.o
	$(CXX) -std=c++17 $(CFLAGS) $^ -o $@ $(LDFLAGS)

# ROM-free neighbouring graphics and palette ownership on both Classic PPUs.
.PHONY: test-classic-bg2
test-classic-bg2: tests/classic-bg2.c tests/main-under-test.o $(filter-out src/main.o,$(OBJS))
	@set -eu; work=$$(mktemp -d); trap 'rm -f "$$work/probe.o" "$$work/check"; rmdir "$$work"' EXIT; \
	$(CC) $(CFLAGS) -c $< -o "$$work/probe.o"; \
	$(CXX) "$$work/probe.o" $(filter %.o,$^) -o "$$work/check" $(LDFLAGS) \
	  -Wl,--wrap=PpuBeginDrawing,--wrap=Overworld_DecompressAndDrawAllQuadrants,--wrap=Overworld_DecompressAndDrawOneQuadrant \
	  -Wl,--wrap=Overworld_HandleOverlaysAndBombDoors,--wrap=OverworldLoadScreensPaletteSet,--wrap=Palette_SetOwBgColor \
	  -Wl,--wrap=Overworld_LoadPalettes,--wrap=InitializeTilesets,--wrap=DecompressAnimatedOverworldTiles $(SDLFLAGS); \
	cd "$$work"; ./check

# Linux, SDL2 and JDK 17. Use the Android input path with the host engine.
.PHONY: test-quick-routing test-touch-routing
test-touch-routing: ROUTING_FLAGS := -DPOCKET_TOUCH_TEST_LAYOUT=1
test-touch-routing: ROUTING_WRAP := -Wl,--wrap=ZeldaReplayActive
test-quick-routing test-touch-routing: $(filter-out src/main.o src/config.o,$(OBJS))
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	for unit in android/tests/$(@:test-%=%).c src/config.c android/app/src/main/cpp/lifecycle.c \
	            android/app/src/main/cpp/touch_input.c android/app/src/main/cpp/touch_bridge.c; do \
	  $(CC) $(CFLAGS) $(ROUTING_FLAGS) -D__ANDROID__ -DSDL_MAIN_HANDLED -ffunction-sections -iquote src \
	    -Iandroid/app/src/main/cpp -I"$$jdk/include" -I"$$jdk/include/linux" \
	    -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	done; \
	$(CXX) "$$work/"*.o $^ -o "$$work/probe" $(LDFLAGS) -Wl,--gc-sections,--wrap=ZeldaRunFrame $(ROUTING_WRAP) $(SDLFLAGS); \
	cd "$$work"; ./probe

# Compare both Android builds to the byte digest captured from Alpha.6.
.PHONY: test-physical-trace
test-physical-trace: $(filter-out src/main.o src/config.o src/quick_draw.o,$(OBJS))
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	for gate in 0 1; do \
	  for unit in android/tests/physical-trace.c src/config.c src/quick_draw.c android/app/src/main/cpp/lifecycle.c \
	              android/app/src/main/cpp/settings_navigation.c android/app/src/main/cpp/touch_*.c; do \
	    $(CC) $(CFLAGS) -D__ANDROID__ -DSDL_MAIN_HANDLED -ffunction-sections -iquote src \
	      -DPOCKET_TOUCH_PRESENTATION=1 -DPOCKET_TOUCH_CONFIG=1 -DPOCKET_TOUCH_GAMEPLAY=$$gate \
	      -Iandroid/app/src/main/cpp -I"$$jdk/include" -I"$$jdk/include/linux" \
	      -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	  done; \
	  $(CXX) "$$work/"*.o $^ -o "$$work/probe" $(LDFLAGS) -Wl,--gc-sections,--wrap=ZeldaRunFrame $(SDLFLAGS); \
	  (cd "$$work"; ./probe > trace; test "$$(wc -l < trace)" -eq 12288; \
	    echo "37b7304bfdc3711ac3d12acc894a8e6aeb67e580fa278b4925f851a4a795cd09  trace" | sha256sum -c -); \
	  echo "PASS 12288 physical input records match Alpha.6, gameplay gate $$gate"; \
	done

# ROM-free production actor, scene capture and room mesh. The standalone harness
# also supports timed OpenGL and GLES runs using the SDL offscreen driver.
.PHONY: test-perf-render
test-perf-render: tests/perf-render
	./tests/perf-render gl plan 1
	./tests/perf-render gl tile-capture 4

tests/perf-render: tests/perf-render.cpp tests/main-under-test.o $(filter-out src/main.o,$(OBJS))
	$(CXX) -std=c++17 $(CFLAGS) $^ -o $@ $(LDFLAGS) -Wl,--wrap=Hd2dScene_Capture $(SDLFLAGS)

.PHONY: test-room-updates
test-room-updates: tests/room-updates.cpp tests/main-under-test.o $(filter-out src/main.o,$(OBJS))
	@set -eu; work=$$(mktemp -d); trap 'rm -f "$$work/check"; rmdir "$$work"' EXIT; \
	$(CXX) -std=c++17 $(CFLAGS) $^ -o "$$work/check" $(LDFLAGS) $(SDLFLAGS); \
	cd "$$work"; ./check

# ROM-free native collision, PPU and HD room capture (GNU linker wrapping).
.PHONY: test-room-wall
test-room-wall: tests/room-wall.c $(OBJS)
	@set -eu; work=$$(mktemp -d); trap 'rm -f "$$work/wall.o" "$$work/check"; rmdir "$$work"' EXIT; \
	$(CC) $(CFLAGS) -c $< -o "$$work/wall.o"; \
	$(CXX) "$$work/wall.o" $(OBJS) -o "$$work/check" $(LDFLAGS) $(SDLFLAGS) -Wl,--wrap=main; \
	cd "$$work"; ./check

# Opt-in host renderer and offscreen SDL probes. Never reuse the test defines
# or their object files for desktop or Android gameplay.
TOUCH_SAMPLES ?= 10000
TOUCH_FLAGS = -DPOCKET_TOUCH_PRESENTATION=1 -Iandroid/app/src/main/cpp
TOUCH_OBJECTS = $(filter-out src/main.o src/opengl.o src/touch_overlay.o,$(OBJS))
.PHONY: test-touch-overlay test-touch-presentation
test-touch-overlay: tests/main-under-test.o src/opengl.o $(TOUCH_OBJECTS)
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	for unit in tests/touch-overlay.c android/app/src/main/cpp/touch_input.c android/app/src/main/cpp/touch_bridge.c; do \
	  $(CC) $(CFLAGS) $(TOUCH_FLAGS) -DPOCKET_TOUCH_BRIDGE_FIXTURE=1 -DPOCKET_TOUCH_TEST_LAYOUT=1 \
	    -I"$$jdk/include" -I"$$jdk/include/linux" -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	done; \
	$(CXX) "$$work/"*.o $^ -o "$$work/probe" $(LDFLAGS) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc $(SDLFLAGS); \
	export SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=1 POCKET_TOUCH_ASSETS="$$PWD/android/app/src/main/assets/touch"; \
	cd "$$work"; ./probe gl $(TOUCH_SAMPLES); MESA_GLES_VERSION_OVERRIDE=3.0 ./probe gles $(TOUCH_SAMPLES)

test-touch-presentation: tests/main-under-test.o $(TOUCH_OBJECTS)
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	for unit in src/opengl.c src/touch_overlay.c android/app/src/main/cpp/touch_input.c; do \
	  $(CC) $(CFLAGS) $(TOUCH_FLAGS) -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	done; \
	$(CXX) -std=c++17 $(CFLAGS) $(TOUCH_FLAGS) tests/touch-presentation.cpp "$$work/"*.o $^ \
	  -o "$$work/show" $(LDFLAGS) -Wl,--wrap=Hd2dScene_Capture,--wrap=Hd2dStage_Capture,--wrap=Hd2d_Draw,--wrap=Hd2d_DrawFlat \
	  -Wl,--wrap=GlslShader_Render,--wrap=SDL_GL_SwapWindow,--wrap=Hd2dStates_Frame $(SDLFLAGS); \
	$(PYTHON) tests/touch-presentation.py "$$work/show" $(if $(TOUCH_OUTPUT),--output "$(TOUCH_OUTPUT)")

# Same surface snapshot, transport and renderer as the Android application.
# The opt-in switch is confined to disposable host objects.
.PHONY: test-touch-session
test-touch-session: tests/main-under-test.o src/opengl.o $(filter-out src/quick_draw.o,$(TOUCH_OBJECTS))
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	export SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=1 POCKET_TOUCH_ASSETS="$$PWD/android/app/src/main/assets/touch"; \
	for gate in 0 1; do \
	  for unit in tests/touch-session.c src/quick_draw.c android/app/src/main/cpp/touch_input.c android/app/src/main/cpp/touch_bridge.c; do \
	    $(CC) $(CFLAGS) $(TOUCH_FLAGS) -DPOCKET_TOUCH_BRIDGE_FIXTURE=1 -DPOCKET_TOUCH_CONFIG=1 -DPOCKET_TOUCH_GAMEPLAY=$$gate \
	      -I"$$jdk/include" -I"$$jdk/include/linux" -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	  done; \
	  $(CXX) "$$work/"*.o $^ -o "$$work/session" $(LDFLAGS) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc $(SDLFLAGS); \
	  (cd "$$work"; MESA_GLES_VERSION_OVERRIDE=3.0 ./session); \
	done

# Run the actual step recorder and replay reader with a test-only integrated controller.
.PHONY: test-touch-quick
test-touch-quick: tests/main-under-test.o src/opengl.o $(filter-out src/quick_draw.o,$(TOUCH_OBJECTS))
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	flags="-DPOCKET_TOUCH_BRIDGE_FIXTURE=1 -DPOCKET_TOUCH_CONFIG=1 -DPOCKET_TOUCH_GAMEPLAY=1"; \
	for unit in src/quick_draw.c src/touch_overlay.c android/app/src/main/cpp/touch_input.c \
	  android/app/src/main/cpp/touch_bridge.c android/app/src/main/cpp/touch_session.c; do \
	  $(CC) $(CFLAGS) $(TOUCH_FLAGS) $$flags -I"$$jdk/include" -I"$$jdk/include/linux" \
	    -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	done; \
	$(CXX) -std=c++17 $(CFLAGS) $(TOUCH_FLAGS) $$flags -DTOUCH_QUICK_TEST=1 tests/test-app.cpp \
	  "$$work/"*.o $^ -o "$$work/quick" $(LDFLAGS) -Wl,--wrap=malloc $(HARNESS_WRAP) $(SDLFLAGS); \
	$(PYTHON) tests/touch-quick.py "$$work/quick"

# Host GLES with the integrated touch owner. Optional TOUCH_WHEEL_OUTPUT
# names an existing absolute directory for raw PPM readbacks.
.PHONY: test-touch-wheel
test-touch-wheel: tests/main-under-test.o src/opengl.o $(filter-out src/quick_draw.o,$(TOUCH_OBJECTS))
	@set -eu; work=$$(mktemp -d); trap 'rm -rf -- "$$work"' EXIT; \
	jdk=$${JAVA_HOME:-$$(dirname "$$(dirname "$$(readlink -f "$$(command -v javac)")")")}; \
	for unit in tests/touch-wheel.c src/quick_draw.c android/app/src/main/cpp/touch_input.c \
	  android/app/src/main/cpp/touch_bridge.c android/app/src/main/cpp/touch_session.c; do \
	  $(CC) $(CFLAGS) $(TOUCH_FLAGS) -DPOCKET_TOUCH_BRIDGE_FIXTURE=1 -DPOCKET_TOUCH_CONFIG=1 -DPOCKET_TOUCH_GAMEPLAY=1 \
	    -I"$$jdk/include" -I"$$jdk/include/linux" -c "$$unit" -o "$$work/$$(basename "$$unit").o"; \
	done; \
	$(CXX) "$$work/"*.o $^ -o "$$work/wheel" $(LDFLAGS) -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc $(SDLFLAGS); \
	export SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=1 POCKET_TOUCH_ASSETS="$$PWD/android/app/src/main/assets/touch"; \
	scenes="$$PWD/tests/touch-presentation-scenes"; cd "$$work"; \
	MESA_GLES_VERSION_OVERRIDE=3.0 ./wheel "$$scenes" $(TOUCH_SAMPLES) "$(TOUCH_WHEEL_OUTPUT)"

.PHONY: test-settings-navigation
test-settings-navigation: tests/main-under-test.o $(filter-out src/main.o hd2d/settings.o,$(OBJS))
	@set -e; work=$$(mktemp -d); trap 'rm -rf "$$work"' EXIT; \
	flags="-DPOCKET_TOUCH_CONFIG=1 -DPOCKET_TOUCH_GAMEPLAY=1 -Iandroid/app/src/main/cpp"; \
	$(CC) $(CFLAGS) $$flags -c android/app/src/main/cpp/settings_navigation.c -o "$$work/menu.o"; \
	$(CC) $(CFLAGS) $$flags -c tests/test-settings-navigation.c -o "$$work/test.o"; \
	$(CXX) -std=c++17 $(CFLAGS) $$flags -D__ANDROID__ -DSDL_MAIN_HANDLED -c hd2d/settings.cpp -o "$$work/settings.o"; \
	$(CXX) "$$work/"*.o $^ -o "$$work/menu" $(LDFLAGS) -Wl,--wrap=Hd2dStates_Time $(SDLFLAGS); \
	cd "$$work" && ./menu

.PHONY: test-touch-menus
test-touch-menus: tests/main-under-test.o $(filter-out src/main.o,$(OBJS))
	@set -e; work=$$(mktemp -d); trap 'rm -rf "$$work"' EXIT; \
	$(CC) $(CFLAGS) -Iandroid/app/src/main/cpp -c tests/test-touch-menus.c -o "$$work/test.o"; \
	$(CC) $(CFLAGS) -c android/app/src/main/cpp/touch_input.c -o "$$work/input.o"; \
	$(CXX) "$$work/"*.o $^ -o "$$work/menus" $(LDFLAGS) $(SDLFLAGS); \
	cd "$$work" && ./menus
