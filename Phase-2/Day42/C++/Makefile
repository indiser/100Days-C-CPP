CXX      ?= g++
CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -g -O1 \
            -fsanitize=address,undefined -fno-omit-frame-pointer

test: test_http_parser
	./test_http_parser

test_http_parser: test_http_parser.cpp http_parser.hpp
	$(CXX) $(CXXFLAGS) test_http_parser.cpp -o $@

# needs clang++
fuzz: fuzz_http_parser.cpp http_parser.hpp
	clang++ -std=c++20 -g -O1 -fsanitize=fuzzer,address,undefined fuzz_http_parser.cpp -o $@

clean:
	rm -f test_http_parser fuzz

.PHONY: test clean