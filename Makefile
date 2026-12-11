# Minecraft C - Makefile
# 跨平台：自動檢測 Windows (MinGW) 或 Linux

CC      = gcc
CFLAGS  = -Wall -Wextra -std=c11 -Iexternal/raylib/include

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

SRC    = main.c
OBJ    = $(SRC:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -o $@ $^ $(LDFLAGS)
ifeq ($(UNAME_S),Linux)
	$(COPY) $(RAYLIB) .
endif

%.o: %.c Minecraft.h
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	$(RUN)

clean:
	-$(CLEAN) *.o
	-$(CLEAN) $(TARGET)
ifeq ($(UNAME_S),Linux)
	-$(CLEAN) libraylib.so*
endif

.PHONY: all run clean