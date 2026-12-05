CC      ?= gcc
CFLAGS  := -std=c11 -Wall -Wextra -Wpedantic -Wconversion -g -O1 \
           -fsanitize=address,undefined -fno-omit-frame-pointer

test: test_http_parser
	./test_http_parser

test_http_parser: test_http_parser.c http_parser.c http_parser.h
	$(CC) $(CFLAGS) test_http_parser.c http_parser.c -o $@

# needs clang
fuzz: fuzz_http_parser.c http_parser.c http_parser.h
	clang -g -O1 -fsanitize=fuzzer,address,undefined fuzz_http_parser.c http_parser.c -o $@

clean:
	rm -f test_http_parser fuzz

.PHONY: test clean