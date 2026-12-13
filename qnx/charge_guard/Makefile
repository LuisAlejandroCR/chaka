# Makefile: builds the QNX charge guard with qcc and its host tests with the PC compiler.
#   make        -> build/charge_guard for QNX 8.0 x86_64 (first: source ~/qnx800/qnxsdp-env.sh)
#   make test   -> build/test_guard, runs on the PC; no QNX needed
CORE := ../../firmware/lib/chaka_core
PURE := guard_policy.c guard_wire.c
HDRS := guard_policy.h guard_wire.h
WARN := -Wall -Wextra

all: build/charge_guard

build/charge_guard: main.c $(PURE) $(HDRS)
	@mkdir -p build
	qcc -Vgcc_ntox86_64 $(WARN) -O2 -o $@ main.c $(PURE) -lsocket

test: build/test_guard
	./build/test_guard

build/test_guard: test/test_guard.cpp $(PURE) $(HDRS) $(CORE)/chaka_wire.cpp $(CORE)/demo_frames.cpp
	@mkdir -p build
	for f in $(PURE:.c=); do $(CC) -std=c11 $(WARN) -Werror -g -fsanitize=address,undefined -c $$f.c -o build/$$f.host.o || exit 1; done
	$(CXX) -std=c++17 $(WARN) -g -fsanitize=address,undefined -I$(CORE) -o $@ test/test_guard.cpp \
	  build/guard_policy.host.o build/guard_wire.host.o $(CORE)/chaka_wire.cpp $(CORE)/demo_frames.cpp

clean:
	rm -rf build

.PHONY: all test clean
