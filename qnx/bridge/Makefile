# Makefile: builds the chaka bridge (resource manager) with qcc and its host tests with the PC compiler.
#   make        -> build/chaka_bridge for QNX 8.0 x86_64 (first: source ~/qnx800/qnxsdp-env.sh)
#   make test   -> build/test_bridge, runs on the PC; no QNX needed
CORE := ../../firmware/lib/chaka_core
PURE := can_text.c bridge_wire.c
HDRS := can_text.h bridge_wire.h
WARN := -Wall -Wextra

all: build/chaka_bridge

build/chaka_bridge: main.c $(PURE) $(HDRS)
	@mkdir -p build
	qcc -Vgcc_ntox86_64 $(WARN) -O2 -o $@ main.c $(PURE) -lsocket

test: build/test_bridge
	./build/test_bridge

build/test_bridge: test/test_bridge.cpp $(PURE) $(HDRS) $(CORE)/chaka_wire.cpp
	@mkdir -p build
	for f in $(PURE:.c=); do $(CC) -std=c11 $(WARN) -Werror -g -fsanitize=address,undefined -c $$f.c -o build/$$f.host.o || exit 1; done
	$(CXX) -std=c++17 $(WARN) -g -fsanitize=address,undefined -I$(CORE) -o $@ test/test_bridge.cpp \
	  $(PURE:%.c=build/%.host.o) $(CORE)/chaka_wire.cpp

clean:
	rm -rf build

.PHONY: all test clean
