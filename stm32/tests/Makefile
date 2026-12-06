CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -Werror -pedantic -O1
CPPFLAGS += -I../bringup/Inc -I../../common

test: test_game test_firmware
	./test_game
	./test_firmware

test_game: test_game.c ../bringup/Src/game.c ../bringup/Inc/game.h ../../common/proto.c ../../common/proto.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_game.c ../bringup/Src/game.c ../../common/proto.c

FIRMWARE_SOURCES = ../bringup/Src/game.c ../bringup/Src/input.c ../bringup/Src/led.c \
	../bringup/Src/link.c ../../common/proto.c

test_firmware: test_firmware.c $(FIRMWARE_SOURCES) $(wildcard ../bringup/Inc/*.h) ../../common/proto.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_firmware.c $(FIRMWARE_SOURCES)

clean:
	rm -f test_game test_firmware test_game.exe test_firmware.exe

.PHONY: test clean
