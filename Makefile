# Minecraft C - Makefile
# 使用 MinGW-w64 gcc 編譯，連結 raylib

CC      = gcc
CFLAGS  = -Wall -Wextra -std=c11 -Iexternal/raylib/include
LDFLAGS = -Lexternal/raylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm

SRC    = main.c
OBJ    = $(SRC:.c=.o)
TARGET = minecraft.exe
RAYDLL = external\raylib\lib\raylib.dll

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -o $@ $^ $(LDFLAGS)
	copy /Y $(RAYDLL) raylib.dll >nul

%.o: %.c Minecraft.h
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	-if exist *.o del /q *.o
	-if exist $(TARGET) del /q $(TARGET)
	-if exist raylib.dll del /q raylib.dll

.PHONY: all run clean
