#pragma once

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

/* Same wire format as C version. Header 16 bytes, network order:
 *  0 u16 magic | 2 u8 version | 3 u8 type | 4 u32 length | 8 u64 seq
 * Tick payload 28 bytes: sym[8] | i64 price | u32 qty | u64 ts_ns
 */
namespace proto {

inline constexpr uint16_t    kMagic      = 0x4D44;
inline constexpr uint8_t     kVersion    = 1;
inline constexpr std::size_t kHdrSize    = 16;
inline constexpr std::size_t kMaxPayload = 65536;
inline constexpr std::size_t kSymLen     = 8;
inline constexpr std::size_t kTickSize   = 28;

enum class MsgType : uint8_t { Subscribe = 1, Tick = 2, Heartbeat = 3, Error = 4 };
constexpr uint8_t u8(MsgType t) { return static_cast<uint8_t>(t); }

struct Header {
    uint16_t magic   = kMagic;
    uint8_t  version = kVersion;
    uint8_t  type    = 0;
    uint32_t length  = 0;
    uint64_t seq     = 0;
};

struct Tick {
    std::array<char, kSymLen> sym{};
    int64_t  price = 0;   /* integer ticks, 4 implied decimals. no double on wire */
    uint32_t qty   = 0;
    uint64_t ts_ns = 0;
};

using HdrBuf  = std::array<uint8_t, kHdrSize>;
using TickBuf = std::array<uint8_t, kTickSize>;

/* symmetric: hton and ntoh */
inline uint64_t hton64(uint64_t v)
{
    if constexpr (std::endian::native == std::endian::big) return v;
    else return __builtin_bswap64(v);
}

inline std::system_error sys_error(const char* what)
{
    return std::system_error(errno, std::generic_category(), what);
}

/* field-by-field, no struct dump */
inline HdrBuf pack(const Header& h)
{
    HdrBuf b{};
    const uint16_t m = htons(h.magic);
    const uint32_t l = htonl(h.length);
    const uint64_t s = hton64(h.seq);
    std::memcpy(b.data(), &m, 2);
    b[2] = h.version;
    b[3] = h.type;
    std::memcpy(b.data() + 4, &l, 4);
    std::memcpy(b.data() + 8, &s, 8);
    return b;
}

inline Header unpack_header(std::span<const uint8_t, kHdrSize> b)
{
    Header h;
    uint16_t m; uint32_t l; uint64_t s;
    std::memcpy(&m, b.data(), 2);
    h.version = b[2];
    h.type    = b[3];
    std::memcpy(&l, b.data() + 4, 4);
    std::memcpy(&s, b.data() + 8, 8);
    h.magic  = ntohs(m);
    h.length = ntohl(l);
    h.seq    = hton64(s);
    return h;
}

inline TickBuf pack(const Tick& t)
{
    TickBuf b{};
    const uint64_t p  = hton64(static_cast<uint64_t>(t.price));
    const uint32_t q  = htonl(t.qty);
    const uint64_t ts = hton64(t.ts_ns);
    std::memcpy(b.data(), t.sym.data(), kSymLen);
    std::memcpy(b.data() + 8, &p, 8);
    std::memcpy(b.data() + 16, &q, 4);
    std::memcpy(b.data() + 20, &ts, 8);
    return b;
}

inline Tick unpack_tick(std::span<const uint8_t, kTickSize> b)
{
    Tick t;
    uint64_t p, ts; uint32_t q;
    std::memcpy(t.sym.data(), b.data(), kSymLen);
    std::memcpy(&p, b.data() + 8, 8);
    std::memcpy(&q, b.data() + 16, 4);
    std::memcpy(&ts, b.data() + 20, 8);
    t.price = static_cast<int64_t>(hton64(p));
    t.qty   = ntohl(q);
    t.ts_ns = hton64(ts);
    return t;
}

/* move-only RAII file descriptor. no leak, no double close */
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    Fd(const Fd&)            = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
    Fd& operator=(Fd&& o) noexcept
    {
        if (this != &o) { reset(); fd_ = std::exchange(o.fd_, -1); }
        return *this;
    }
    ~Fd() { reset(); }

    int  get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }
    void reset() { if (fd_ >= 0) { ::close(fd_); fd_ = -1; } }

private:
    int fd_ = -1;
};

/* Ok / Eof(clean close before any byte) / Protocol(bad frame).
 * I/O errors and mid-message EOF throw std::system_error. */
enum class RecvStatus { Ok, Eof, Protocol };

class Connection {
public:
    explicit Connection(Fd fd) : fd_(std::move(fd)) {}

    void send_all(std::span<const uint8_t> data)
    {
        const uint8_t* p = data.data();
        std::size_t    n = data.size();
        while (n) {
            const ssize_t w = ::send(fd_.get(), p, n, MSG_NOSIGNAL);   /* no SIGPIPE */
            if (w < 0) {
                if (errno == EINTR) continue;
                throw sys_error("send");
            }
            p += w;
            n -= static_cast<std::size_t>(w);
        }
    }

    RecvStatus recv_all(std::span<uint8_t> buf)
    {
        std::size_t got = 0;
        while (got < buf.size()) {
            const ssize_t r = ::recv(fd_.get(), buf.data() + got, buf.size() - got, 0);
            if (r < 0) {
                if (errno == EINTR) continue;
                throw sys_error("recv");
            }
            if (r == 0) {
                if (got == 0) return RecvStatus::Eof;
                throw std::system_error(ECONNRESET, std::generic_category(), "recv: truncated");
            }
            got += static_cast<std::size_t>(r);
        }
        return RecvStatus::Ok;
    }

    /* header+payload in ONE send: one syscall, one packet */
    void send_msg(MsgType type, uint64_t seq, std::span<const uint8_t> payload)
    {
        Header h;
        h.type   = u8(type);
        h.length = static_cast<uint32_t>(payload.size());
        h.seq    = seq;
        const HdrBuf hb = pack(h);

        std::vector<uint8_t> out(kHdrSize + payload.size());
        std::memcpy(out.data(), hb.data(), kHdrSize);
        if (!payload.empty()) std::memcpy(out.data() + kHdrSize, payload.data(), payload.size());
        send_all(out);
    }

    RecvStatus recv_msg(Header& h, std::vector<uint8_t>& payload)
    {
        HdrBuf hb;
        if (recv_all(hb) == RecvStatus::Eof) return RecvStatus::Eof;
        h = unpack_header(hb);
        /* validate BEFORE allocating or reading payload */
        if (h.magic != kMagic || h.version != kVersion || h.length > kMaxPayload)
            return RecvStatus::Protocol;
        payload.resize(h.length);
        if (h.length && recv_all(payload) == RecvStatus::Eof)
            throw std::system_error(ECONNRESET, std::generic_category(), "recv: truncated");
        return RecvStatus::Ok;
    }

private:
    Fd fd_;
};

}  // namespace proto