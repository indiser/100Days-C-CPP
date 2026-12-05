# 100 Days of C & C++
### A Deep Systems Roadmap — Memory, Concurrency, Compilers, Trading, Graphics, and More

> *Build everything twice. Once in C to feel the machine. Once in C++ to see what abstraction costs.*

---

## What This Is

A structured 100-day curriculum covering low-level systems programming in both C and C++ — not toy programs, not tutorials. Every day targets a real concept, builds a real artifact, and documents what broke and why. Domains span trading systems, graphics, audio DSP, security, machine learning, blockchain, embedded, and game dev.

The rule: study the concept cold first. Then build in C. Then build in C++. Then write down what broke.

---

## Progress

| Phase | Days | Theme | Status |
|---|---|---|---|
| **Phase 0** | 1–5 | Toolchain & Modern Gap-Fill | ✅ Complete |
| **Phase 1** | 6–30 | Memory & Systems, Domain-Flavored | ✅ Complete |
| **Phase 2** | 31–55 | Concurrency, Networking, OS | 🔄 In Progress (Day 41) |
| **Phase 3** | 56–90 | Language Internals + Applied Domain Sprints | ⏳ Upcoming |
| **Phase 4** | 91–100 | Capstones | ⏳ Upcoming |

---

## Phase 0 — Toolchain & Modern Gap-Fill `Days 1–5`

Getting the environment right and filling modern C/C++ gaps before touching systems code.

| Day | Concept | Highlight |
|---|---|---|
| [Day 1](Phase-0/Day1/Readme.md) | Optimization & Codegen | Benchmarked string-reverse across `-O0`–`-O3`. Proved 3.3× cliff at O0→O1, near-zero gain O2→O3. Read the asm diff by hand. |
| [Day 2](Phase-0/Day2/Readme.md) | Modern Generics | `_Generic` dispatch in C11 vs C++20 `concepts`/`requires`. Proved `NDEBUG` silently kills `assert`, `static_assert` is immune. |
| [Day 3](Phase-0/Day3/Readme.md) | Build Systems | CMake multi-target: static lib, shared lib, two executables. Proved shared-lib deploy risk by deleting the `.dll` and watching it crash. |
| [Day 4](Phase-0/Day4/Readme.md) | Profiling | Naive → loop-reordered → tiled matrix multiply. ~10× speedup from one loop-order swap, further ~30% from tiling. `perf` hardware counters unreliable in this env — wall-clock told the real story. |
| [Day 5](Phase-0/Day5/Readme.md) | Fuzzing | libFuzzer harness on a hand-rolled TLV parser. C and C++ versions, ASan/UBSan wired. 33M+ execs, bounds check held. Bug-trap variant (intentional overflow) still open. |

---

## Phase 1 — Memory & Systems, Domain-Flavored `Days 6–30`

Every day targets a memory or systems concept, applied to a real domain — trading, graphics, embedded, game dev, security.

| Day | Concept | Domain | Highlight |
|---|---|---|---|
| [Day 6](Phase-1/Day6/Readme.md) | Arena Allocators | `GAME` | Bump-pointer arena backed by `VirtualAlloc` (Windows). C++ version exposed as a pluggable `Allocator` for `std::vector`. O(1) bulk reset, no per-object free. |
| [Day 7](Phase-1/Day7/Readme.md) | Alignment & Padding | `TRADE` | Cache-aligned `MarketTick` via `alignas(64)`. Concurrent false-sharing benchmark — proved the cost in wall-clock time, not just theory. |
| [Day 8](Phase-1/Day8/Readme.md) | `mmap` | `DB` | Memory-mapped grep vs `fread`-based grep. Win32 `CreateFileMapping`/`MapViewOfFile`, RAII-wrapped C++ version. Prefetch hint via `PrefetchVirtualMemory`. |
| [Day 9](Phase-1/Day9/Readme.md) | Buddy Allocator | `EMBED` | Power-of-two splitting, XOR buddy address, free-list coalescing. 5000-round stress test: no overlaps, full coalesce back to single root block verified by assertion. |
| [Day 10](Phase-1/Day10/Readme.md) | Cache-Friendly Layout | `GFX` | AoS vs SoA particle system. SoA 1.2–2.5× faster in timing. Cache-miss counters contradicted theory — WSL `perf` unreliable, honest about it. |
| [Day 11](Phase-1/Day11/Readme.md) | Lock-Free Basics | `TRADE` | SPSC + MPMC bounded queues. Vyukov sequence-per-slot design. 4 producers × 100k items, verified under ThreadSanitizer: 0 drops, 0 dupes, 0 corruption. Hardest day so far. |
| [Day 12](Phase-1/Day12/Readme.md) | Smart Pointer Internals | `SYS` | Manual refcounted pointer in C. Hand-rolled `unique_ptr` (move-only, deleted copy) and `shared_ptr` (control block, copy bumps refcount) in C++. |
| [Day 13](Phase-1/Day13/Readme.md) | Binary Serialization | `TRADE` | FIX-like market-data serializer. Manual big-endian encode/decode in C. C++ version adds `write_be<T>`/`read_be<T>` template dispatch via `if constexpr`. |
| [Day 14](Phase-1/Day14/Readme.md) | Endianness / Binary Formats | `GFX` | Byte-exact BMP parser+writer. `#pragma pack(1)` struct overlay, row-padding handled, color inversion. C++ version wrapped in `BMPImage` RAII class. |
| [Day 15](Phase-1/Day15/Readme.md) | Signal Handling | `SYS` | `SIGSEGV` handler with `backtrace_symbols_fd`. Stack-overflow detection via `sigaltstack` + `si_addr` range check. Async-signal-safe throughout (`write()`, not `printf`). |
| [Day 16](Phase-1/Day16/Readme.md) | String Interning & COW | `LANG` | Hash-based interning pool (open addressing, FNV-1a) for O(1) equality. Reference-counted copy-on-write string in C++ — copy is O(1), write triggers `detach_if_shared()`. |
| [Day 17](Phase-1/Day17/Readme.md) | Memory Interception & Leak Tracking | `MEM` | Three hook strategies: LD_PRELOAD + `dlsym(RTLD_NEXT)`, macro redirection, global `operator new/delete` overload. Reentrancy guard is the real boss fight. Leak detection confirmed on real leaks. |
| [Day 18](Phase-1/Day18/Readme.md) | Placement Construction | `GAME` | `FixedObjectPool<T, Capacity>` — `alignas` byte storage, `::new (address) T(args...)` construction, explicit `ptr->~T()` destruction. Slot reuse confirmed via valgrind: zero leaks, pool never touches the heap. |
| [Day 19](Phase-1/Day19/Readme.md) | Tagged Unions | `GAME` | `enum` tag + raw `union` in C vs `std::variant` + `std::visit` + `overloaded` trick in C++. Both versions same output shape, same `sizeof` (12 bytes) — variant costs nothing extra over raw union, just adds compile-time safety. |
| [Day 20](Phase-1/Day20/Readme.md) | Bit-Packed Structures | `GAME` | 12-bitboard chess engine. Push-move = shift not per-square update. Knight attacks with file-wraparound guards. `constexpr` board construction proved via `static_assert`. Push-move overwrite bug caught by deliberately placing a blocker. |
| [Day 21](Phase-1/Day21/Readme.md) | Small String Optimization (SSO) | `LANG` | Tagged-union string, 14/15-byte inline cap. Alloc-count proof via tracked wrappers — `assert(malloc_count == 0)` on short-string paths. Growth strategy: `capacity * 2`, not `newLen * 2`. Full RAII in C++: copy/move ctor, move assignment, self-move guard. |
| [Day 22](Phase-1/Day22/Readme.md) | Ring Buffers | `AUDIO` | Lock-free SPSC ring buffer, unmasked monotonic indices. Wraparound seeded near `SIZE_MAX` to force arithmetic to cross overflow boundary mid-test. 100M ops, TSan + ASan clean. Real-time audio demo: 88,320 frames, no lock/alloc in callback. |
| [Day 23](Phase-1/Day23/Readme.md) | Object Pools | `GAME` | Free-list-in-slot allocation, O(1) alloc/free. Pool-vs-malloc benchmark: ~1300x gap (0.061s vs 81.5s, 100 rounds × 100k objects). Double-free guard via `in_use` tag. C++ RAII `acquire()` returns `unique_ptr` with custom deleter. |
| [Day 24](Phase-1/Day24/Readme.md) | High-Perf Hash Maps | `TRADE` | Open-addressed flat array, linear probing, tombstone delete, resize at 0.7 load. Benchmark vs `std::unordered_map`: custom wins lookup by ~3x (5.6ms vs 15.8ms, N=100k). Tombstone reuse on insert shortens future probe chains. |
| [Day 25](Phase-1/Day25/Readme.md) | Paged Storage | `DB` | SQLite-pager-style buffer pool: LRU eviction, pin counts, free list in freed pages. Dirty/clean tracked via `pwrite_count`. Crash safety tested via `DestroyNoFlush()` — uncommitted write confirmed absent on reopen. C++ `PageGuard` RAII auto-unpins. |
| [Day 26](Phase-1/Day26/Readme.md) | Zero-Copy Parsing | `TRADE` | Market-data feed parser, zero heap allocations in hot path. `memcpy`-based unaligned reads (not pointer cast — strict aliasing UB). Partial trailing tick handled by returning consumed byte count. `string_view` in C++ bundles pointer+length safely. |
| [Day 27](Phase-1/Day27/Readme.md) | Custom STL Allocators | `GAME` | Arena allocator plugged into `std::vector` and `std::list`. Rebind exercised via `std::list` (forces `allocator_traits` rebind to node type). Doubling growth waste measured: 496 bytes abandoned for 512 bytes live. `shared_ptr` stats removed — it was a hidden heap alloc. |
| [Day 28](Phase-1/Day28/Readme.md) | Undefined Behavior Catalog | `SEC` | 5 UB categories in C, 4 in C++. Same source, two build flags, two observable behaviors. Strict aliasing: `0` at -O0 → `100` at -O3. UBSan doesn't catch aliasing — only opt-level result divergence proves it. Unaligned access "works" on x86, SIGBUS on ARM. |
| [Day 29](Phase-1/Day29/Readme.md) | Benchmark Harness | `TRADE` | Latency micro-benchmark: warm-up discard, mean/min/max/stddev/p50/p99, dead-code-elimination guard via `asm volatile`. `clock_gettime(CLOCK_MONOTONIC_RAW)` in C, `std::chrono::steady_clock` in C++. Hashmap benchmark rotates all 500 keys — no single lucky probe chain. |
| [Day 30](Phase-1/Day30/Readme.md) | Checkpoint: LRU Price Cache | `TRADE` | Hashmap + DLL, O(1) get/put, eviction. C: hand-rolled chained hash table. C++: templated `LRUCache<K,V>`, sentinel nodes, `unordered_map` lookup. Benchmark: C 52.3M ops/sec vs C++ 4.8M ops/sec — gap attributed to `unordered_map` node allocs + no `reserve()`, not yet confirmed. |

---

## Phase 2 — Concurrency, Networking, OS `Days 31–55`

Thread lifecycle, atomics, lock-free queues, `epoll`, coroutines, raw sockets, HTTP, WebSocket, DNS, RPC, shared memory, containers, async logging.

| Day | Concept | Domain | Highlight |
|---|---|---|---|
| [Day 31](Phase-2/Day31/Readme.md) | Thread Lifecycle | `TRADE` | Fixed-size worker pool, pull-pattern over pre-assignment. Partial-spawn failure only joins threads actually created. `std::cout` chained `<<` is not atomic — proved by visible interleaving, fixed with `ostringstream` + dedicated `print_mutex`. |
| [Day 32](Phase-2/Day32/Readme.md) | Atomics & Ordering | `TRADE` | Cache-line-padded `Ticker`, release/acquire on `seq` as the publish hinge. CAS retry loop for `update_if_higher`. Ordering benchmark numbers don't cleanly separate on single-core — logged honestly, not story-fitted. |
| [Day 33](Phase-2/Day33/Readme.md) | Lock-Free Stack | `TRADE` | Treiber stack with 128-bit tagged pointers (`CMPXCHG16B`) to defeat ABA + hazard pointers to close the use-after-free window tagging alone doesn't cover. Two real bugs caught by TSan only — not by reading the code. C++ uses bulk `steal()` via `exchange()` to sidestep both problems structurally. |
| [Day 34](Phase-2/Day34/Readme.md) | Real Thread Pools | `SYS` | Fixed-size worker pool, circular buffer job queue. C: `pthread` + mutex + condition variable. C++: templated `enqueue()` returns `std::future<T>` via `std::packaged_task` in `shared_ptr` (bridges non-copyable packaged_task into `std::function`). |
| [Day 35](Phase-2/Day35/Readme.md) | Async I/O (`epoll`) | `NET` | Edge-triggered event loop, market-data feed handler. `data.ptr` sentinel trick avoids fd-to-state lookup table. Write path buffers response, arms `EPOLLOUT`, drains on writability. C++ `Reactor` class with polymorphic `EventHandler` dispatch. Double-dispatch bug caught and fixed. |
| [Day 36](Phase-2/Day36/Readme.md) | Coroutines | `GAME` | NPC scripting demo. C: raw `ucontext_t` per NPC, `swapcontext` yield points, `uc_link` auto-returns to main. C++: `Generator<T>` with `promise_type`, `co_yield` per action — compiler builds the state machine, no manual stack or global index hack. |
| [Day 37](Phase-2/Day37/Readme.md) | Actor Model | `TRADE` | Order-routing actor system. C: Vyukov-style lock-free MPSC queue, tagged-union messages. C++: router + worker pool, symbol-hashed dispatch, blocking `Mailbox` with backpressure, 4 producers × 10k orders. Destructor-order bug caught: router must be joined before workers destruct. |
| [Day 38](Phase-2/Day38/Readme.md) | Producer-Consumer at Scale | `AUDIO` | 3-stage audio pipeline (producer → filter → consumer), bounded queues, poison-pill shutdown. C: `pthread_mutex` + two `pthread_cond_t`, `CHECK_PTHREAD` macro on every call. C++: `BoundedPipelineQueue<T, Capacity>` template, `unique_lock` + lambda predicate. 100,000 frames, TSan-clean (C side). |
| [Day 39](Phase-2/Day39/Readme.md) | Locks From Scratch | `TRADE` | Spinlock via `atomic_flag` + `_mm_pause()`, benchmarked vs `pthread_mutex`/`std::mutex`. C++ `LockGuard` RAII wrapper. Results contradicted — C used 4 threads, C++ used 2, different timing methods. Experiment design flaw documented, not papered over. |
| [Day 40](Phase-2/Day40/Readme.md) | Deadlock Detection | `SYS` | Resource-allocation graph + DFS cycle detection on every lock call. Detection happens before the real lock — cycle-closing request denied, physical deadlock never forms. 5/5 runs clean in both C and C++. Half-fixed bugs documented: dead `get_thread_id()` helper never called, `worker_2`/`worker_3` catch blocks not patched. |
| [Day 41](Phase-2/Day41/Readme.md) | Raw Sockets + Binary Protocol | `TRADE` | Blocking TCP server/client, length-prefixed binary protocol (16-byte header, field-by-field pack/unpack, no struct dump). `recv_all`/`send_all` loops handle short reads. Hostile client modes: slow (1 byte/20ms), garbage, huge length, truncated. C client to C++ server interop confirmed. ASan + UBSan clean. |

*Days 42–55 upcoming: HTTP/WebSocket, DNS, shared memory IPC, async logging, and more.*

---

## Phase 3 — Language Internals + Applied Domain Sprints `Days 56–90`

**3A Compilers & VMs** — Lexer → parser → AST → bytecode → stack VM → GC → JIT basics  
**3B Graphics** — Rasterizer, 3D math pipeline, ray tracer, image processing  
**3C Audio & DSP** — Sine/square wave synth, FFT from scratch, real-time effects  
**3D Security & Crypto** — SHA-256, AES, Diffie-Hellman, `seccomp-bpf` sandboxing  
**3E Machine Learning** — Linear algebra lib, gradient descent, MLP + backprop, decision tree  
**3F Trading & Quant** — Order book, matching engine, feed handler, backtester, Black-Scholes  
**3G Blockchain** — Merkle trees, proof-of-work miner  
**3H Embedded & Robotics** — Bare-metal patterns, PID controller, Kalman filter  

---

## Phase 4 — Capstones `Days 91–100`

**Capstone A (91–95):** Full low-latency trading system — order book + matching engine + feed handler + risk checks + backtester. C and C++ versions, latency benchmarked head-to-head.

**Capstone B (96–100):** One of:
- Game engine with ECS, physics, and renderer
- Security toolkit with network scanning and intrusion detection
- ML anomaly detection on streaming market data

---

## Toolchain

```
Compilers   gcc/g++, clang/clang++
Debuggers   gdb, lldb
Sanitizers  -fsanitize=address,undefined,thread
Profiling   perf, valgrind, strace
Build       CMake, Ninja
Analysis    clang-tidy, cppcheck, godbolt.org
```

---

## Reference Library

| Book | Used In |
|---|---|
| *C Programming: A Modern Approach* — K.N. King | Phase 0–1 |
| *Effective Modern C++* — Scott Meyers | Phase 0–2 |
| *C++ Templates: The Complete Guide* — Vandevoorde/Josuttis/Gregor | Phase 1–3 |
| *The Linux Programming Interface* — Michael Kerrisk | Phase 2 |
| *Crafting Interpreters* — Robert Nystrom | Phase 3A |
| *Physically Based Rendering* | Phase 3B |
| *Trading and Exchanges* — Larry Harris | Phase 3F |
| *Mastering Bitcoin* | Phase 3G |
| *Building Low Latency Applications with C++* — Sourav Ghosh | Phase 4 |
| *C++ Concurrency in Action* — Anthony Williams | Phase 2–4 |

All books are in [`/Books`](Books/).

---

## Daily Ritual

1. Study the concept cold — no coding until the theory is clear
2. Build the C version — feel where the language gives you nothing
3. Build the C++ version — see what abstraction buys and what it costs
4. Write down what broke and what you'd actually ship
5. Commit both

---

## Parallel Tracks

- [`indiser/DSA-Placement-Prep`](https://github.com/indiser/DSA-Placement-Prep) — algorithm reps, running in parallel
