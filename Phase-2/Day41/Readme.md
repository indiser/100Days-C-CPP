# Day 41 — Raw Sockets + Custom Binary Protocol (TCP Market-Data Feed)

## What
Blocking, single-client TCP server and client speaking a hand-rolled length-prefixed binary protocol. Client sends `SUBSCRIBE <symbol>`, server streams 10 `TICK` messages (symbol, price, qty, timestamp) then a `HEARTBEAT`. Built twice on the same wire format: C (free functions, int return codes) and C++20 (RAII `Fd`/`Connection`, `std::span`, exceptions). C client against C++ server and C++ client against C server both work, so the protocol is the contract, not the language.

'Raw sockets' in the syllabus means the BSD sockets API over plain TCP (`SOCK_STREAM`). Not `SOCK_RAW`, no packet crafting.

The actual lesson: TCP is a byte stream, not a message stream. One `send` can arrive as several `recv`s or merge with the next one. Every message needs framing and every read needs a loop.

## Files
- `day41_c/proto.h` — constants, `msg_header`/`tick` structs, field-by-field `hdr_pack`/`hdr_unpack`/`tick_pack`/`tick_unpack`, `hton64`, `send_all`/`recv_all` loops, `send_msg`/`recv_msg` framing
- `day41_c/server.c` — blocking `socket` → `setsockopt(SO_REUSEADDR)` → `bind` → `listen` → `accept` loop, `serve()` dispatches on message type
- `day41_c/client.c` — connects, sends `SUBSCRIBE`, prints ticks, plus the hostile-input modes
- `day41_c/Makefile` — `all`, `run-server`, `run-client`, `test`, `clean`
- `day41_cpp/proto.hpp` — same wire format; `Fd` (move-only RAII), `Connection` (owns `Fd`), `RecvStatus`, `pack`/`unpack_*`
- `day41_cpp/server.cpp` — `Listener` (RAII listening socket), `Session` (per-connection decode, dispatch by `MsgType`)
- `day41_cpp/client.cpp` — same modes as the C client
- `day41_cpp/Makefile` — same targets, `-std=c++20`

## Build
```
cd day41_c   && make
cd day41_cpp && make
```
Both build into `build/` with `-Wall -Wextra -g -fsanitize=address,undefined`. C++ needs g++ with C++20 (`std::span`, `<bit>`).

## Run
```
make run-server                       # terminal 1, port 9000
make run-client                       # terminal 2
make run-client MODE=slow SYM=MSFT    # modes: normal | slow | garbage | huge | trunc
make test                             # start server, run good + hostile clients, assert, kill server
```
`PORT` and `TESTPORT` are overridable. Test ports: C 9055, C++ 9056.

## Wire Format
```
header, 16 bytes, network byte order
  0  u16 magic     0x4D44
  2  u8  version   1
  3  u8  type      1 SUBSCRIBE, 2 TICK, 3 HEARTBEAT, 4 ERROR
  4  u32 length    payload bytes
  8  u64 seq

TICK payload, 28 bytes
  0  char[8] sym   NUL padded
  8  i64 price     integer ticks, 4 implied decimals (1000000 = 100.0000)
 16  u32 qty
 20  u64 ts_ns     CLOCK_REALTIME nanoseconds
```
`SUBSCRIBE` payload = 1 to 8 bytes of symbol. `ERROR` payload = ASCII reason. `HEARTBEAT` payload = empty.

## Design
- Length-prefixed framing: fixed 16-byte header, then exactly `length` bytes of payload. Receiver reads the header exactly, validates it, reads the payload exactly, dispatches on `type`.
- `recv_all`/`send_all` loop until done and handle short counts and `EINTR`. `recv` returning 0 means the peer closed: clean if zero bytes were read, `ECONNRESET` if it happened mid-message.
- Validation happens before the payload read or allocation. Bad magic, bad version, or `length > MAX_PAYLOAD` is a protocol violation: server sends `ERROR` and drops the client. Without the length check a remote peer picks your allocation size.
- Pack and unpack field by field with `htons`/`htonl`/`hton64`. No struct dump, so padding and host endianness never reach the wire. `hton64` is symmetric (same function both directions); C checks endianness at runtime, C++ uses `std::endian` at compile time.
- Price is `int64_t` ticks with 4 implied decimals. No `double` on the wire.
- `MSG_NOSIGNAL` on every `send`: a dead peer gives `EPIPE` instead of a `SIGPIPE` that kills the server.
- Error models differ on purpose. C: return codes (`1` ok, `0` EOF, `-1` I/O error, `-2` protocol violation) checked at every call site. C++: expected cases are `RecvStatus` (`Ok`/`Eof`/`Protocol`), real failures throw `std::system_error` with `strerror` text, and `Fd` closes on every path through RAII.
- C++ `send_msg` builds header + payload in one buffer and does one `send`. The C version does two (header, then payload).

## Hostile Client Modes
- `normal` — good subscribe, expect 10 ticks + `HEARTBEAT`
- `slow` — frame sent one byte at a time, 20 ms apart. Proves framing is real and not luck from one `recv` returning the whole message
- `garbage` — 24 bytes of `X`. Bad magic, expect `ERROR: bad frame`, client dropped
- `huge` — valid header, `length = 0xFFFFFFFF`. Rejected before any payload read or allocation
- `trunc` — header promises 4 bytes, sends 2, closes. Server hits mid-message EOF, logs it, survives

## Results
`make test` on both builds, 1 run each, Ubuntu 24.04, gcc/g++ 13.3, ASan + UBSan on:
```
PASS normal
PASS slow
PASS garbage
PASS huge
PASS trunc
PASS normal
```
exit 0 on both. Sample `normal` output (tail):
```
seq=9 TICK AAPL px=100.0112 qty=237 ts=...
seq=10 HEARTBEAT
```
`garbage` and `huge` client output: `ERROR: bad frame`. C server log on `trunc`: `recv: Connection reset by peer`.

Interop (1 run each): C client to C++ server OK, C++ client to C server OK, C `slow` client to C++ server OK.

Not measured: repeated runs (Day 40 style 5x), a WSL run, any latency or throughput number.

## Correctness Notes — Known Gaps Still In The Code
- No `recv` timeout on either server. A client that connects and goes silent holds the only accept slot forever. `SO_RCVTIMEO` not set.
- Single client, blocking I/O. One slow client stalls everyone. Deliberate for today, this is the `epoll` problem from Day 35.
- Possible RST race on `garbage` and `huge`: server reads only the 16-byte header, leaves bytes unread in its receive buffer, then `close()`. Linux sends RST when closing with unread data, which can destroy the `ERROR` message before the client reads it. Passed in my runs, so I have not seen it flake, but it is a race and not a guarantee.
- `trunc` test asserts only the client's own output (`closed`). Server survival is proven indirectly by the final `normal` run. Weak assertion.
- Cost not measured. C does two `send`s per message. C++ allocates a `std::vector` on every `send_msg`. `TCP_NODELAY` not set. ASan is on by default, so any timing taken with the default flags is meaningless.
- C `rand()` is never seeded, so every server start produces the same price walk. C++ seeds from `std::random_device`.
- `seq` is written but never checked by the receiver. A dropped or reordered message would go unnoticed. TCP makes it unlikely, but the field currently does nothing.
- Server binds `INADDR_LOOPBACK` only. Fine for tests, needs a conscious change before use across machines.

## Todo Next
- Add `SO_RCVTIMEO` to both servers, add a `silent` client mode (connect, send nothing) and test the timeout
- Fix the RST risk: `shutdown(SHUT_WR)` and drain unread bytes before `close()` on protocol error. Loop the `garbage` test 100x before and after
- Benchmark C vs C++ at `-O2` (`make clean` first, flags are not tracked), replace the per-message `std::vector` with a stack buffer, record the real numbers here
- Run `make test` 5x on WSL and paste real output over the Results section
- Make the receiver check `seq` continuity, or drop the field
- Move to Day 42