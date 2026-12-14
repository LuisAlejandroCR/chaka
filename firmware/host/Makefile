# Makefile: the real firmware of both boards built for the PC (Linux or WSL2), to rehearse with no hardware.
#   make -> build/gateway and build/test_bench, started by tools/host/rehearse.py --no-boards
#   make test -> build/test_loop: the loop() of the car with a clock of its own, one millisecond per turn
# Each main.cpp is compiled from a copy in build/, next to a made-up secrets.h: the real one is never read.
CORE := $(wildcard ../lib/chaka_core/*.cpp)
HDRS := $(wildcard *.h ../lib/chaka_core/*.h ../include/*.h ../src/*/*.h)
FLAGS := -std=gnu++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I. -I../lib/chaka_core -I../include -I../src/common

all: build/gateway build/test_bench

build/gateway: EXTRA := -DHOST_GATEWAY
build/gateway build/test_bench: build/%: ../src/%/main.cpp host_board.cpp $(CORE) $(HDRS)
	@mkdir -p build
	printf '#define WIFI_SSID "host"\n#define WIFI_PASS ""\n' > build/secrets.h
	cp $< build/$*_main.cpp
	$(CXX) $(FLAGS) $(EXTRA) -I../src/$* -o $@ build/$*_main.cpp host_board.cpp $(CORE)

test: build/test_loop
	./build/test_loop

build/test_loop: test_loop.cpp ../src/test_bench/main.cpp $(CORE) $(HDRS)
	@mkdir -p build
	$(CXX) $(FLAGS) -I../src/test_bench -o $@ test_loop.cpp $(CORE)

clean:
	rm -rf build

.PHONY: all test clean
