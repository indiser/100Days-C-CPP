/* usage: client [ip] [port] [symbol] [mode]
 * mode: normal | slow (1 byte at a time) | garbage | huge (len=0xFFFFFFFF) | trunc (half frame, close)
 */
#include <netinet/in.h>

#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "proto.hpp"

using namespace proto;
using namespace std::chrono_literals;

namespace {

Connection connect_to(const std::string& ip, uint16_t port)
{
    Fd fd(::socket(AF_INET, SOCK_STREAM, 0));
    if (!fd) throw sys_error("socket");

    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port   = htons(port);
    if (::inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1) throw std::invalid_argument("bad ip");
    if (::connect(fd.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) throw sys_error("connect");

    return Connection(std::move(fd));
}

}  // namespace

int main(int argc, char** argv)
{
    try {
        const std::string ip   = argc > 1 ? argv[1] : "127.0.0.1";
        const uint16_t    port = argc > 2 ? static_cast<uint16_t>(std::stoi(argv[2])) : 9000;
        const std::string sym  = argc > 3 ? argv[3] : "AAPL";
        const std::string mode = argc > 4 ? argv[4] : "normal";

        if (sym.empty() || sym.size() > kSymLen) {
            std::fprintf(stderr, "symbol 1..%zu chars\n", kSymLen);
            return 1;
        }

        Connection conn = connect_to(ip, port);

        Header h;
        h.type   = u8(MsgType::Subscribe);
        h.length = static_cast<uint32_t>(sym.size());
        if (mode == "huge") h.length = 0xFFFFFFFFu;

        std::vector<uint8_t> frame(kHdrSize + sym.size());
        const HdrBuf hb = pack(h);
        std::memcpy(frame.data(), hb.data(), kHdrSize);
        std::memcpy(frame.data() + kHdrSize, sym.data(), sym.size());

        if (mode == "garbage") frame.assign(kHdrSize + kSymLen, uint8_t{'X'});
        if (mode == "trunc")   frame.resize(kHdrSize + 2);   /* header promises more than sent */

        if (mode == "slow") {
            for (std::size_t i = 0; i < frame.size(); i++) {
                conn.send_all(std::span<const uint8_t>(&frame[i], 1));
                std::this_thread::sleep_for(20ms);
            }
        } else {
            conn.send_all(frame);
        }

        if (mode == "trunc") {
            std::puts("sent half frame, closed");
            return 0;   /* conn dtor closes */
        }

        std::vector<uint8_t> payload;
        for (;;) {
            switch (conn.recv_msg(h, payload)) {
            case RecvStatus::Eof:
                std::puts("server closed");
                return 0;
            case RecvStatus::Protocol:
                std::fputs("server sent bad frame\n", stderr);
                return 1;
            case RecvStatus::Ok:
                break;
            }

            switch (static_cast<MsgType>(h.type)) {
            case MsgType::Tick:
                if (payload.size() == kTickSize) {
                    const Tick t = unpack_tick(std::span<const uint8_t, kTickSize>(payload.data(), kTickSize));
                    std::printf("seq=%" PRIu64 " TICK %.*s px=%" PRId64 ".%04" PRId64 " qty=%u ts=%" PRIu64 "\n",
                                h.seq, static_cast<int>(kSymLen), t.sym.data(),
                                t.price / 10000, t.price % 10000, t.qty, t.ts_ns);
                }
                break;
            case MsgType::Heartbeat:
                std::printf("seq=%" PRIu64 " HEARTBEAT\n", h.seq);
                return 0;
            case MsgType::Error:
                std::printf("ERROR: %.*s\n", static_cast<int>(payload.size()),
                            reinterpret_cast<const char*>(payload.data()));
                return 0;
            default:
                std::printf("seq=%" PRIu64 " unknown type %u\n", h.seq, static_cast<unsigned>(h.type));
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}