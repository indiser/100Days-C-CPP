/*
 * clang -g -O1 -fsanitize=fuzzer,address,undefined fuzz_http_parser.c http_parser.c -o fuzz
 * ./fuzz -max_len=4096 -max_total_time=120
 *
 * Properties checked:
 *  1. no crash / sanitizer hit
 *  2. whole-buffer parse == byte-by-byte parse (same result code)
 *  3. every slice stays inside the input
 */
#include "http_parser.h"

#include <stdint.h>
#include <stdlib.h>

static void in_bounds(http_slice s, size_t size)
{
    if (s.off > size || s.len > size - s.off) abort();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const char *buf = (const char *)data;
    http_parser a, b;
    http_result ra, rb = HTTP_NEED_MORE;

    http_parser_init(&a);
    ra = http_parser_feed(&a, buf, size);

    http_parser_init(&b);
    for (size_t n = 1; n <= size; n++) {
        rb = http_parser_feed(&b, buf, n);
        if (rb != HTTP_NEED_MORE) break;
    }

    if (ra != rb) abort();

    if (ra == HTTP_OK) {
        in_bounds(a.method, size);
        in_bounds(a.uri, size);
        in_bounds(a.body, size);
        for (size_t i = 0; i < a.nheaders; i++) {
            in_bounds(a.headers[i].name, size);
            in_bounds(a.headers[i].value, size);
        }
        if (a.pos > size) abort();
    }
    return 0;
}