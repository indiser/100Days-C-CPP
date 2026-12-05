/* usage: client [ip] [port] [symbol] [mode]
 * mode: normal | slow (1 byte at a time) | garbage | huge (len=0xFFFFFFFF) | trunc (half frame, close)
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <inttypes.h>
#include <netinet/in.h>
#include "proto.h"

int main(int argc, char **argv)
{
    const char *ip   = argc > 1 ? argv[1] : "127.0.0.1";
    int         port = argc > 2 ? atoi(argv[2]) : 9000;
    const char *sym  = argc > 3 ? argv[3] : "AAPL";
    const char *mode = argc > 4 ? argv[4] : "normal";
    size_t slen = strlen(sym);

    if (slen == 0 || slen > SYM_LEN) { fprintf(stderr, "symbol 1..%d chars\n", SYM_LEN); return 1; }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port   = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) { fprintf(stderr, "bad ip\n"); return 1; }
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("connect"); return 1; }

    uint8_t frame[HDR_SIZE + SYM_LEN];
    struct msg_header h = { PROTO_MAGIC, PROTO_VER, MSG_SUBSCRIBE, (uint32_t)slen, 0 };
    if (!strcmp(mode, "huge")) h.length = 0xFFFFFFFFu;
    hdr_pack(frame, &h);
    memcpy(frame + HDR_SIZE, sym, slen);
    size_t flen = HDR_SIZE + slen;

    if (!strcmp(mode, "garbage")) { memset(frame, 'X', sizeof frame); flen = sizeof frame; }
    if (!strcmp(mode, "trunc"))   { flen = HDR_SIZE + 2; }   /* header promises more than sent */

    if (!strcmp(mode, "slow")) {
        for (size_t i = 0; i < flen; i++) {
            if (send_all(fd, frame + i, 1) < 0) { perror("send"); return 1; }
            usleep(20000);
        }
    } else if (send_all(fd, frame, flen) < 0) {
        perror("send");
        return 1;
    }

    if (!strcmp(mode, "trunc")) { close(fd); puts("sent half frame, closed"); return 0; }

    static uint8_t payload[MAX_PAYLOAD];
    for (;;) {
        int r = recv_msg(fd, &h, payload, sizeof payload);
        if (r == 0)  { puts("server closed"); break; }
        if (r == -1) { perror("recv"); break; }
        if (r == -2) { fprintf(stderr, "server sent bad frame\n"); break; }

        if (h.type == MSG_TICK && h.length == TICK_SIZE) {
            struct tick t;
            tick_unpack(payload, &t);
            printf("seq=%" PRIu64 " TICK %.8s px=%" PRId64 ".%04" PRId64 " qty=%u ts=%" PRIu64 "\n",
                   h.seq, t.sym, t.price / 10000, t.price % 10000, t.qty, t.ts_ns);
        } else if (h.type == MSG_HEARTBEAT) {
            printf("seq=%" PRIu64 " HEARTBEAT\n", h.seq);
            break;
        } else if (h.type == MSG_ERROR) {
            printf("ERROR: %.*s\n", (int)h.length, (char *)payload);
            break;
        } else {
            printf("seq=%" PRIu64 " unknown type %u\n", h.seq, h.type);
        }
    }
    close(fd);
    return 0;
}