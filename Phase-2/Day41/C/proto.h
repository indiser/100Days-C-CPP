#ifndef PROTO_H
#define PROTO_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>

/* wire header, 16 bytes, all multi-byte fields network order:
 *  0  u16 magic
 *  2  u8  version
 *  3  u8  type
 *  4  u32 payload length
 *  8  u64 seq
 */
#define PROTO_MAGIC 0x4D44
#define PROTO_VER   1
#define HDR_SIZE    16
#define MAX_PAYLOAD 65536
#define SYM_LEN     8
#define TICK_SIZE   28   /* sym[8] + i64 price + u32 qty + u64 ts_ns */

enum { MSG_SUBSCRIBE = 1, MSG_TICK = 2, MSG_HEARTBEAT = 3, MSG_ERROR = 4 };

struct msg_header {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;
    uint32_t length;
    uint64_t seq;
};

struct tick {
    char     sym[SYM_LEN];
    int64_t  price;   /* integer ticks, 4 implied decimals. no double on wire */
    uint32_t qty;
    uint64_t ts_ns;
};

/* symmetric: same fn for hton and ntoh */
static inline uint64_t hton64(uint64_t v)
{
    if (htonl(1) == 1) return v;
    return ((uint64_t)htonl((uint32_t)(v & 0xFFFFFFFFu)) << 32) | htonl((uint32_t)(v >> 32));
}

/* field-by-field, no struct dump: no padding or endian surprises */
static inline void hdr_pack(uint8_t *b, const struct msg_header *h)
{
    uint16_t m = htons(h->magic);
    uint32_t l = htonl(h->length);
    uint64_t s = hton64(h->seq);
    memcpy(b, &m, 2);
    b[2] = h->version;
    b[3] = h->type;
    memcpy(b + 4, &l, 4);
    memcpy(b + 8, &s, 8);
}

static inline void hdr_unpack(const uint8_t *b, struct msg_header *h)
{
    uint16_t m; uint32_t l; uint64_t s;
    memcpy(&m, b, 2);
    h->version = b[2];
    h->type    = b[3];
    memcpy(&l, b + 4, 4);
    memcpy(&s, b + 8, 8);
    h->magic  = ntohs(m);
    h->length = ntohl(l);
    h->seq    = hton64(s);
}

static inline void tick_pack(uint8_t *b, const struct tick *t)
{
    uint64_t p  = hton64((uint64_t)t->price);
    uint32_t q  = htonl(t->qty);
    uint64_t ts = hton64(t->ts_ns);
    memcpy(b, t->sym, SYM_LEN);
    memcpy(b + 8, &p, 8);
    memcpy(b + 16, &q, 4);
    memcpy(b + 20, &ts, 8);
}

static inline void tick_unpack(const uint8_t *b, struct tick *t)
{
    uint64_t p, ts; uint32_t q;
    memcpy(t->sym, b, SYM_LEN);
    memcpy(&p, b + 8, 8);
    memcpy(&q, b + 16, 4);
    memcpy(&ts, b + 20, 8);
    t->price = (int64_t)hton64(p);
    t->qty   = ntohl(q);
    t->ts_ns = hton64(ts);
}

/* 0 ok, -1 error */
static inline int send_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);   /* no SIGPIPE */
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* 1 ok, 0 clean EOF before any byte, -1 error (EOF mid-read -> ECONNRESET) */
static inline int recv_all(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = recv(fd, p + got, n - got, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) {
            if (got == 0) return 0;
            errno = ECONNRESET;
            return -1;
        }
        got += (size_t)r;
    }
    return 1;
}

static inline int send_msg(int fd, uint8_t type, uint64_t seq, const void *payload, uint32_t len)
{
    uint8_t hb[HDR_SIZE];
    struct msg_header h = { PROTO_MAGIC, PROTO_VER, type, len, seq };
    hdr_pack(hb, &h);
    if (send_all(fd, hb, HDR_SIZE) < 0) return -1;
    if (len && send_all(fd, payload, len) < 0) return -1;
    return 0;
}

/* 1 ok, 0 clean EOF, -1 io error, -2 protocol violation */
static inline int recv_msg(int fd, struct msg_header *h, void *payload, size_t cap)
{
    uint8_t hb[HDR_SIZE];
    int r = recv_all(fd, hb, HDR_SIZE);
    if (r <= 0) return r;
    hdr_unpack(hb, h);
    if (h->magic != PROTO_MAGIC || h->version != PROTO_VER || h->length > cap)
        return -2;   /* check length BEFORE reading payload */
    if (h->length) {
        r = recv_all(fd, payload, h->length);
        if (r <= 0) {
            if (r == 0) errno = ECONNRESET;
            return -1;
        }
    }
    return 1;
}

#endif