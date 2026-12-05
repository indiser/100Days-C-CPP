SHELL    := /bin/bash
CXX      = g++
CXXFLAGS = -std=c++20 -Wall -Wextra -g -fsanitize=address,undefined
BUILD    := build
PORT     ?= 9000
TESTPORT ?= 9056
SYM      ?= AAPL
MODE     ?= normal

.PHONY: all run-server run-client test clean

all: $(BUILD)/server $(BUILD)/client

$(BUILD)/%: %.cpp proto.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $< -o $@

$(BUILD):
	mkdir -p $@

# terminal 1
run-server: $(BUILD)/server
	./$(BUILD)/server $(PORT)

# terminal 2. make run-client MODE=slow|garbage|huge|trunc SYM=MSFT
run-client: $(BUILD)/client
	./$(BUILD)/client 127.0.0.1 $(PORT) $(SYM) $(MODE)

# start server, hit with good + hostile clients, assert, kill server
test: all
	@set -u; \
	./$(BUILD)/server $(TESTPORT) > $(BUILD)/server.log 2>&1 & \
	pid=$$!; sleep 0.5; fail=0; \
	check() { \
	  out=$$(timeout 15 ./$(BUILD)/client 127.0.0.1 $(TESTPORT) $(SYM) $$1 2>&1); \
	  if echo "$$out" | grep -q "$$2"; then echo "PASS $$1"; \
	  else echo "FAIL $$1"; echo "$$out"; fail=1; fi; \
	}; \
	check normal  HEARTBEAT; \
	check slow    HEARTBEAT; \
	check garbage "bad frame"; \
	check huge    "bad frame"; \
	check trunc   "closed"; \
	check normal  HEARTBEAT; \
	kill $$pid 2>/dev/null; wait $$pid 2>/dev/null; \
	if [ $$fail -ne 0 ]; then echo "--- server.log"; cat $(BUILD)/server.log; fi; \
	exit $$fail

clean:
	rm -rf $(BUILD)