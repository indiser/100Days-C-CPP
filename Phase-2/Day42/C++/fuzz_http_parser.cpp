/*
 * clang++ -std=c++20 -g -O1 -fsanitize=fuzzer,address,undefined fuzz_http_parser.cpp -o fuzz
 * ./fuzz -max_len=4096 -max_total_time=120
 *
 * Properties:
 *  1. no crash / sanitizer hit
 *  2. whole-buffer parse == byte-by-byte parse: same result AND same full state
 *  3. every slice stays inside the input
 */
#include "http_parser.hpp"

#include <cstdint>
#include <cstdlib>
#include <string_view>

static void in_bounds(http::Slice s, std::size_t size)
{
    if (s.off > size || s.len > size - s.off) std::abort();
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const std::string_view buf{reinterpret_cast<const char*>(data), size};

    http::Parser a;
    const http::Result ra = a.feed(buf);

    http::Parser b;
    http::Result rb = http::Result::NeedMore;
    for (std::size_t n = 1; n <= size; ++n) {
        rb = b.feed(buf.substr(0, n));
        if (rb != http::Result::NeedMore) break;
    }

    if (ra != rb || !(a == b)) std::abort();

    if (ra == http::Result::Ok) {
        in_bounds(a.method(), size);
        in_bounds(a.uri(), size);
        in_bounds(a.body(), size);
        for (const http::Header& h : a.headers()) {
            in_bounds(h.name, size);
            in_bounds(h.value, size);
        }
        if (a.consumed() > size) std::abort();
    }
    return 0;
}