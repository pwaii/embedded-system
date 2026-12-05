# PC unit tests for esp32/src/bridge.cpp + outbox.cpp (no board needed)
#   make -C esp32/test_host
CXX      ?= g++
CC       ?= gcc
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -I../src -I../../common
CFLAGS   ?= -std=c99 -Wall -Wextra -Werror -O1 -I../../common

test: test_bridge
	./test_bridge

proto.o: ../../common/proto.c ../../common/proto.h
	$(CC) $(CFLAGS) -c -o $@ $<

test_bridge: test_bridge.cpp ../src/bridge.cpp ../src/outbox.cpp ../src/bridge.h ../src/outbox.h ../src/config.h proto.o
	$(CXX) $(CXXFLAGS) -o $@ test_bridge.cpp ../src/bridge.cpp ../src/outbox.cpp proto.o

clean:
	rm -f test_bridge test_bridge.exe proto.o

.PHONY: test clean
