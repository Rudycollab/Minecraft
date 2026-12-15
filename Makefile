# Minecraft C - Makefile
# 跨平台：自動檢測 Windows (MinGW) 或 Linux

CC      = gcc
CFLAGS  = -Wall -Wextra -std=c11 -Iexternal/raylib/include -MMD -MP

UNAME_S := $(shell uname -s)

ifeq ($(UNAME_S),Linux)
  LDFLAGS  = -Lexternal/raylib/lib -lraylib -lGL -lm -lpthread -ldl -lrt -lX11 -Wl,-rpath,'$$ORIGIN'
  TARGET   = minecraft
  RAYLIB   = external/raylib/lib/libraylib.so*
  COPY     = cp -f
  CLEAN    = rm -f
  RUN      = ./$(TARGET)
endif

ifeq ($(OS),Windows_NT)
  LDFLAGS  = -Lexternal/raylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm
  TARGET   = minecraft.exe
  RAYDLL   = external/raylib/lib/raylib.dll
  COPY     = copy /Y
  CLEAN    = del /q
  RUN      = $(TARGET)
endif

SRC    = main.c core.c blocks.c worldgen.c rendering.c physics.c player.c save.c gui.c audio.c mobs.c fluid.c falling.c craft.c
OBJ    = $(SRC:.c=.o)
DEP    = $(OBJ:.o=.d)

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -o $@ $^ $(LDFLAGS)
ifeq ($(UNAME_S),Linux)
	$(COPY) $(RAYLIB) .
endif

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	$(RUN)

clean:
	-$(CLEAN) *.o
	-$(CLEAN) *.d
	-$(CLEAN) $(TARGET)
ifeq ($(UNAME_S),Linux)
	-$(CLEAN) libraylib.so*
endif

-include $(DEP)

.PHONY: all run clean