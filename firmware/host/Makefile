# Makefile: the real firmware of both boards built for the PC (Linux or WSL2), to rehearse with no hardware.
#   make -> build/gateway and build/test_bench, started by tools/host/rehearse.py --no-boards
#   make test -> build/test_loop and build/test_box: the loop() of the car and of the box, with a clock of their own and one
#                millisecond per turn. The box has its real speaker, screen and painter too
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

test: build/test_loop build/test_box
	./build/test_loop
	./build/test_box

build/test_loop: test_loop.cpp ../src/test_bench/main.cpp $(CORE) $(HDRS)
	@mkdir -p build
	$(CXX) $(FLAGS) -I../src/test_bench -o $@ test_loop.cpp $(CORE)

IDF := driver/i2s.h esp_attr.h esp_heap_caps.h esp_partition.h esp_timer.h lgfx_panel.h $(addprefix freertos/,FreeRTOS.h queue.h semphr.h task.h)
BOX := $(addprefix ../src/gateway/,main.cpp screen_task.cpp speaker.cpp clip_frame.cpp)

build/test_box: test_box.cpp $(BOX) $(CORE) $(HDRS)
	@mkdir -p build/idf/driver build/idf/freertos
	for h in $(IDF); do echo '#include "esp_idf.h"' > build/idf/$$h; done
	printf '#define WIFI_SSID "host"\n#define WIFI_PASS ""\n' > build/secrets.h
	cp ../src/gateway/main.cpp build/gateway_main.cpp
	$(CXX) -Ibuild/idf $(FLAGS) -I../src/gateway -pthread -o $@ test_box.cpp build/gateway_main.cpp ../src/gateway/speaker.cpp ../src/gateway/clip_frame.cpp $(CORE)

clean:
	rm -rf build

.PHONY: all test clean
