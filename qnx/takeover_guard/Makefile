# Makefile: builds the QNX takeover guard with qcc and its host tests with the PC compiler.
#   make        -> build/takeover_guard for QNX 8.0 x86_64 (first: source ~/qnx800/qnxsdp-env.sh)
#   make test   -> build/test_takeover, runs on the PC; no QNX needed
CORE := ../../firmware/lib/chaka_core
PURE := takeover_policy.c takeover_frames.c ../bridge/can_text.c
HDRS := takeover_policy.h takeover_frames.h takeover_limits.h ../bridge/can_text.h
FIRMWARE := $(CORE)/takeover_frames.cpp $(CORE)/car_inputs.cpp $(CORE)/motor_rule.cpp
WARN := -Wall -Wextra

all: build/takeover_guard

build/takeover_guard: main.c $(PURE) $(HDRS)
	@mkdir -p build
	qcc -Vgcc_ntox86_64 $(WARN) -O2 -o $@ main.c $(PURE)

test: build/test_takeover
	./build/test_takeover

build/test_takeover: test/test_takeover.cpp $(PURE) $(HDRS) $(FIRMWARE)
	@mkdir -p build
	for f in $(PURE); do $(CC) -std=c11 $(WARN) -Werror -g -fsanitize=address,undefined -c $$f -o build/$$(basename $$f .c).host.o || exit 1; done
	$(CXX) -std=c++17 $(WARN) -g -fsanitize=address,undefined -I$(CORE) -o $@ test/test_takeover.cpp \
	  $(patsubst %.c,build/%.host.o,$(notdir $(PURE))) $(FIRMWARE)

clean:
	rm -rf build

.PHONY: all test clean
