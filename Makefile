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

.PHONY: all clean clean_obj clean_gen test-terrain test-draw-ranges test-draw-ranges-render test-perches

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
	@$(RM) $(OBJS) $(TARGET_EXEC) tests/terrain-test.out tests/draw-ranges-test.out tests/draw-ranges-render.out tests/perch-test.o tests/perch-test.out
clean_gen:
	@$(RM) $(RES) zelda3_assets.dat assets/zelda3_assets.dat assets/*.txt tables/*.png assets/sprites/*.png assets/*.yaml
	@rm -rf assets/__pycache__ assets/dungeon assets/img assets/overworld assets/sound
# Everything that shares the HD-2D headers
# A changed header rebuilds everything that may use it.
$(OBJS) tests/perch-test.o: $(wildcard hd2d/*.h src/*.h snes/*.h)


# ROM-free terrain checks. Use production mesh builders without the game entry point.
test-terrain: tests/terrain-test.out
	./tests/terrain-test.out

tests/terrain-test.out: tests/terrain-test.cpp hd2d/terrain.o hd2d/rooms.o hd2d/towers.o hd2d/grove.o hd2d/pipes.o
	$(CXX) -std=c++17 $(CFLAGS) $^ -o $@ $(LDFLAGS)

test-draw-ranges: tests/draw-ranges-test.out
	./tests/draw-ranges-test.out

tests/draw-ranges-test.out: tests/draw-ranges-test.cpp hd2d/draw_ranges.h third_party/gl_core/gl_core_3_1.h
	$(CXX) -std=c++17 $(CFLAGS) $< -o $@ $(LDFLAGS)

# Opt-in ROM-free renderer fixture (SDL desktop OpenGL, GNU linker wrapping).
tests/draw-ranges-render.out: tests/draw-ranges-render.cpp $(OBJS)
	$(CXX) -std=c++17 $(CFLAGS) $^ -o $@ $(LDFLAGS) $(SDLFLAGS) -Wl,--wrap=main,--wrap=Hd2dScene_Capture,--wrap=Hd2dStage_Capture,--wrap=Dungeon_ObjectTiles

test-draw-ranges-render: tests/draw-ranges-render.out
	$(PYTHON) tests/draw-ranges-render.py ./tests/draw-ranges-render.out

# ROM-free perch visibility, using the game's sprite capture and desktop renderer.
tests/perch-test.o: hd2d/scene.c

tests/perch-test.out: tests/perch-test.o $(filter-out hd2d/scene.o,$(OBJS))
	$(CXX) $^ -o $@ $(LDFLAGS) $(SDLFLAGS) -Wl,--wrap=main,--wrap=Hd2dScene_Capture,--wrap=Hd2dStage_Capture,--wrap=Hd2dScene_Ahead,--wrap=SDL_GL_SwapWindow

test-perches: tests/perch-test.out
	./tests/perch-test.out
