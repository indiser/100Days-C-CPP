# Day 42 — HTTP/1.1 Request Parser (Incremental State Machine)

## What
Incremental HTTP/1.1 request parser (RFC 9112), byte-driven state machine, built twice with the same logic: C (plain structs, int return codes) and C++20 (header-only, `std::string_view`, `std::optional`, `std::span`, `constexpr`). The caller keeps one growing buffer and calls `feed` after every `recv`; the parser resumes where it stopped and never rescans. Tokens are stored as `(offset, len)` slices into the caller's buffer, not pointers, so the buffer can be `realloc`'d between feeds.

The actual lesson: `recv` hands you arbitrary chunks. A parser that only works when the whole request arrives in one read is not a parser. The core test is byte-by-byte feeding: parsing 1 byte at a time must give exactly the same result as parsing the whole buffer.

Second lesson: framing rules are security rules. Content-Length vs Transfer-Encoding disagreements are how request smuggling works, so those checks live in one function (`finish_headers`) and fail closed.

## Files
- `day42_c/http_parser.h` — result/state enums, `http_slice`/`http_header`/`http_parser` structs, limits, API
- `day42_c/http_parser.c` — the state machine, `finish_headers` (body framing + smuggling rules), `http_header_get`, `http_error_status`
- `day42_c/test_http_parser.c` — 115 checks: valid, byte-by-byte equivalence, pipelining, 21 invalid cases, limits, realloc safety
- `day42_c/fuzz_http_parser.c` — libFuzzer harness (whole vs split equality, slice bounds)
- `day42_c/Makefile` — `test`, `fuzz`, `clean`
- `day42_cpp/http_parser.hpp` — header-only C++20 parser (`http::Parser`), needs the definition visible for `constexpr`
- `day42_cpp/test_http_parser.cpp` — 162 checks: same cases as C plus compile-time parse, exactly-64-headers, `reset()`, `status_code`
- `day42_cpp/fuzz_http_parser.cpp` — libFuzzer harness, compares the entire parser state, not just the result code
- `day42_cpp/Makefile` — `test`, `fuzz`, `clean`, `-std=c++20`

## Build
```
cd day42_c   && make test
cd day42_cpp && make test
```
Both build with `-Wall -Wextra -Wpedantic -Wconversion -g -O1 -fsanitize=address,undefined`. C++ adds `-Wshadow` and needs C++20 (`std::span`, `starts_with`, defaulted `operator==`). `make fuzz` needs clang (`-fsanitize=fuzzer`), gcc cannot build it.

## Usage
```c
http_parser p;
http_parser_init(&p);
/* after every recv(), buf holds the request from byte 0, len = total bytes so far */
http_result r = http_parser_feed(&p, buf, len);
/* HTTP_NEED_MORE -> recv more. HTTP_OK -> request complete. else -> send http_error_status(r) and close */
http_slice_eq(buf, p.method, "GET");
```
```cpp
http::Parser p;
auto r = p.feed(std::string_view{buf, len});
p.method().view(buf);
p.header(buf, "host");        // std::optional<std::string_view>, case-insensitive
```
After `Ok`, `pos` / `consumed()` is the request size, so the next pipelined request starts at `buf + pos`.

## Parser Design
```
request     = method SP target SP "HTTP/1." ("0"/"1") CRLF
              *( field-name ":" OWS field-value OWS CRLF )
              CRLF
              [ body of Content-Length bytes ]
```
13 states: `METHOD, URI, VERSION, VERSION_LF, HDR_START, HDR_NAME, HDR_OWS, HDR_VALUE, HDR_LF, END_LF, BODY, DONE, ERR`.

Limits, enforced while parsing, not after buffering:
```
method        16 bytes
URI           8192 bytes             -> 414
headers       64 fields              -> 431
head total    65536 bytes            -> 431
body          1 MiB                  -> 413
```

Results and status codes:
```
OK / NEED_MORE        no status (parse done / feed more)
BAD_REQUEST           400
BODY_TOO_LARGE        413
URI_TOO_LONG          414
HEADERS_TOO_LARGE     431
NOT_IMPLEMENTED       501   (any Transfer-Encoding, chunked not built)
VERSION               505   (well-formed HTTP/x.y that is not 1.0 or 1.1)
```

## Design
- Resumable by construction: `pos` is the only cursor. `feed` takes the whole buffer so far and continues from `pos`. One byte at a time or all at once gives the same state. Tested.
- Offsets, not pointers: a slice is `(off, len)`. Realloc of the caller's buffer between feeds cannot dangle anything. Tested with a freed-and-replaced buffer.
- `HDR_OWS` re-dispatches the first value byte with `continue` (no `pos++`) instead of consuming it, so value start is recorded exactly once. Trailing whitespace is trimmed at CR by walking `end` back.
- Header-name charset is RFC 9110 `tchar`. Space before the colon fails because space is not a `tchar`, no special case needed. A line starting with SP/HT (obs-fold) fails the same way at `HDR_START`.
- Request-smuggling rules in `finish_headers`, run once at the blank line: `Content-Length` + `Transfer-Encoding` together is 400, two `Content-Length` with different values is 400, `Content-Length` must be digits only with an overflow check (no sign, no space, no empty), `Transfer-Encoding` alone is 501, HTTP/1.1 needs exactly one `Host`.
- Error is sticky: after a failure `feed` keeps returning the same error. Done is sticky too.
- Body: `OK` is returned only when the full `Content-Length` bytes are in the buffer. Until then `NEED_MORE`.
- Strict on purpose, stricter than the RFC in two places: leading CRLF before the request line is rejected (RFC 9112 says a server SHOULD ignore at least one), and `Content-Length: 5, 5` list form is rejected (RFC allows rejecting or collapsing it).
- C++ vs C. Bought: `string_view` slices (no ptr+len pair to mismatch), `enum class`, `optional` instead of out-params, `std::array` + `span` for headers, defaulted `operator==` (one line to compare the whole parser state in tests), and `constexpr`: the parser runs at compile time, there is a `static_assert` that parses a POST. C cannot do that. Cost: header-only (`constexpr` needs the body visible, compile time up), and `Slice::view` uses `substr`, which throws `out_of_range` if the offset is past the buffer. Inside `noexcept` that is `std::terminate`. The C version reads out of bounds silently instead. Loud crash beats quiet memory bug, but either way the caller must pass the same logical buffer the parser saw.

## Tests
- Valid (5): plain GET with OWS trimming and case-insensitive lookup, POST with body, HTTP/1.0 with no Host, duplicate identical `Content-Length`, empty and tab-padded header values. Each one parsed whole and byte-by-byte, results compared. C++ compares the entire parser state.
- Invalid (21), each checked whole and split, same error both ways: bare LF, space before colon, no Host, duplicate Host, conflicting `Content-Length`, `Content-Length` + `Transfer-Encoding`, `Transfer-Encoding` alone, obs-fold, NUL in a value, `HTTP/2.0`, `HTTP/1.1x`, `FTP/1.1`, `Content-Length` of `-1`, `+5`, empty, 23 digits (overflow), 2097152 (too large), empty method, empty URI, no colon, leading CRLF.
- Limits: URI over 8192, 65 headers, header block that never ends, incomplete head returns `NEED_MORE` not an error, sticky error, buffer replaced between feeds. C++ also checks exactly 64 headers passes and `reset()` reuses the parser.
- Pipelining: two requests in one buffer, the second parsed from `buf + pos`.
- Mutation run (not committed, my sandbox only): 2,000,000 random mutations of 4 seed requests per language, calling the same function as the libFuzzer harness. Properties: no crash or sanitizer hit, whole result == split result, slices inside the input. No failures.

## Results
`make test` on both builds, 1 run each, Ubuntu 24.04, gcc/g++ 13.3, ASan + UBSan on, zero warnings under `-Wall -Wextra -Wpedantic -Wconversion` (+ `-Wshadow` for C++):
```
C    : 115 checks, 0 failures
C++  : 162 checks, 0 failures
```
Mutation driver: `2M mutations ok` for C and for C++. `make test` also worked on WSL (author run, output not pasted here).

Not measured: any libFuzzer run (no clang available when this was built, `make fuzz` never executed), parse throughput or latency, C vs C++ speed, repeated runs, a real client or server on top of this.

## What Broke
- First C test build: gcc `-Warray-bounds` caught my own test bug. The URI-too-long test copied a 24-byte tail from a 22-byte string literal. Fixed with `sizeof tail - 1`.
- First C++ build on my machine: dozens of errors (`‘http’ has not been declared`, redefinition of `main`). Cause was not the code. A C test file had been saved over `http_parser.hpp`, so the header contained `malloc` and `int main(void)`. Re-saved the right file, clean build. Check `head -1 http_parser.hpp` (must be `#pragma once`) before debugging anything else.

## Correctness Notes — Known Gaps Still In The Code
- No chunked decoding. Any `Transfer-Encoding` returns 501. A client that sends chunked uploads cannot talk to this.
- Body is not streamed. `OK` waits for the whole body, so the caller buffers up to head (64 KiB) + body (1 MiB) per connection.
- Request target is only checked byte by byte (printable ASCII, no space, length). No origin-form / absolute-form / authority-form check, no percent-decoding, no path normalization. Method is any `tchar` string, not checked against a method list or uppercase.
- `Host` value is counted but never validated. An empty or garbage `Host` passes.
- Duplicate headers are kept as separate entries. `header()` / `http_header_get` return the first match only, no comma-combining.
- No per-header size limit, only the 64 KiB head total. One huge header can eat the whole budget.
- `Connection`, `Expect: 100-continue`, `Upgrade` are parsed as plain headers and ignored. No keep-alive logic.
- `Slice::view` and `http_slice_eq` trust the caller's buffer. Wrong buffer: C++ terminates, C reads out of bounds.
- Obs-text bytes (0x80 and up) are allowed in header values, rejected in the URI. Not verified against every RFC edge.
- Mutation fuzz is not coverage guided and only starts from 4 seeds. The real libFuzzer harness exists but has not been run, so fuzz coverage is weaker than the tests make it look.
- Fixed limits are compile-time constants, not tuned against anything.
- I wrote the first versions with help and have not yet rewritten the core cases from memory. Reading the code is not the same as owning it.

## Todo Next
- Run `make fuzz` on both for 2+ minutes with clang, paste the real output here, add any crash input as a test
- Commit the mutation driver or delete the claim
- Mutation-test the tests: remove the `continue` in `HDR_OWS`, flip `>=` to `>` in the head-size check, delete the trailing-OWS trim, and record which tests fail and which do not (a test that stays green is a hole)
- Rewrite `HDR_NAME` and `HDR_VALUE` from memory without looking, make the tests pass
- Add chunked decoding (`Transfer-Encoding: chunked`, chunk sizes, trailers) and turn the 501 case into a real feature
- Validate `Host` and the request-target forms, add a per-header size limit
- Benchmark parse throughput (MB/s and requests/s) for whole-buffer vs 1-byte feeding, C vs C++, at `-O2` without sanitizers, record the real numbers here
- Day 43: put this behind a multithreaded server, which also brings the read timeout and slow-client questions