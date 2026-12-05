#include <netinet/in.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "proto.hpp"

using namespace proto;
using namespace std::chrono_literals;

namespace {

uint64_t now_ns()
{
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count());
}

/* RAII listening socket */
class Listener {
public:
    explicit Listener(uint16_t port)
    {
        fd_ = Fd(::socket(AF_INET, SOCK_STREAM, 0));
        if (!fd_) throw sys_error("socket");

        int on = 1;
        if (::setsockopt(fd_.get(), SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) < 0)
            throw sys_error("setsockopt");

        sockaddr_in a{};
        a.sin_family      = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port        = htons(port);
        if (::bind(fd_.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) throw sys_error("bind");
        if (::listen(fd_.get(), 16) < 0) throw sys_error("listen");
    }

    Connection accept()
    {
        for (;;) {
            const int c = ::accept(fd_.get(), nullptr, nullptr);
            if (c >= 0) return Connection(Fd(c));
            if (errno == EINTR) continue;
            throw sys_error("accept");
        }
    }

private:
    Fd fd_;
};

/* per-connection protocol handler: decode -> dispatch by type */
class Session {
public:
    explicit Session(Connection& conn) : conn_(conn) {}

    void run()
    {
        Header h;
        std::vector<uint8_t> payload;
        for (;;) {
            switch (conn_.recv_msg(h, payload)) {
            case RecvStatus::Eof:
                std::puts("peer closed");
                return;
            case RecvStatus::Protocol:
                std::fputs("bad frame, dropping client\n", stderr);
                send_error("bad frame");
                return;
            case RecvStatus::Ok:
                break;
            }
            if (!dispatch(h, payload)) return;
        }
    }

private:
    bool dispatch(const Header& h, std::span<const uint8_t> payload)
    {
        switch (static_cast<MsgType>(h.type)) {
        case MsgType::Subscribe:
            return on_subscribe(payload);
        case MsgType::Heartbeat:
            conn_.send_msg(MsgType::Heartbeat, seq_++, {});
            return true;
        default:
            send_error("unknown type");
            return false;
        }
    }

    bool on_subscribe(std::span<const uint8_t> payload)
    {
        if (payload.empty() || payload.size() > kSymLen) {
            send_error("bad symbol");
            return false;
        }
        Tick t;
        std::memcpy(t.sym.data(), payload.data(), payload.size());

        std::uniform_int_distribution<int> step(-100, 100);
        std::uniform_int_distribution<uint32_t> qty(1, 500);
        int64_t px = 1'000'000;   /* 100.0000 */

        for (int i = 0; i < 10; i++) {
            px += step(rng_);
            t.price = px;
            t.qty   = qty(rng_);
            t.ts_ns = now_ns();
            const TickBuf buf = pack(t);
            conn_.send_msg(MsgType::Tick, seq_++, buf);
            std::this_thread::sleep_for(100ms);
        }
        conn_.send_msg(MsgType::Heartbeat, seq_++, {});
        return true;
    }

    /* best effort: peer may already be gone */
    void send_error(std::string_view why)
    {
        try {
            conn_.send_msg(MsgType::Error, 0,
                           std::span<const uint8_t>(
                               reinterpret_cast<const uint8_t*>(why.data()), why.size()));
        } catch (const std::system_error&) {
        }
    }

    Connection&  conn_;
    uint64_t     seq_ = 0;
    std::mt19937 rng_{std::random_device{}()};
};

}  // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    try {
        const uint16_t port = argc > 1 ? static_cast<uint16_t>(std::stoi(argv[1])) : 9000;
        Listener listener(port);
        std::printf("listening on 127.0.0.1:%u\n", static_cast<unsigned>(port));

        for (;;) {
            Connection conn = listener.accept();
            std::puts("client connected");
            try {
                Session(conn).run();
            } catch (const std::system_error& e) {
                std::fprintf(stderr, "session: %s\n", e.what());
            }
            /* conn dtor closes fd, even on exception */
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
        return 1;
    }
}