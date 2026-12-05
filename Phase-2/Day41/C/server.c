#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <netinet/in.h>
#include "proto.h"

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int send_err(int fd, const char *why)
{
    return send_msg(fd, MSG_ERROR, 0, why, (uint32_t)strlen(why));
}

static void serve(int cfd)
{
    static uint8_t payload[MAX_PAYLOAD];
    struct msg_header h;
    uint64_t seq = 0;

    for (;;) {
        int r = recv_msg(cfd, &h, payload, sizeof payload);
        if (r == 0)  { puts("peer closed"); return; }
        if (r == -1) { perror("recv"); return; }
        if (r == -2) { fprintf(stderr, "bad frame, dropping client\n"); send_err(cfd, "bad frame"); return; }

        switch (h.type) {
        case MSG_SUBSCRIBE: {
            if (h.length == 0 || h.length > SYM_LEN) { send_err(cfd, "bad symbol"); return; }
            struct tick t;
            memset(&t, 0, sizeof t);
            memcpy(t.sym, payload, h.length);
            int64_t px = 1000000;   /* 100.0000 */
            for (int i = 0; i < 10; i++) {
                uint8_t buf[TICK_SIZE];
                px += (rand() % 201) - 100;
                t.price = px;
                t.qty   = 1 + (uint32_t)(rand() % 500);
                t.ts_ns = now_ns();
                tick_pack(buf, &t);
                if (send_msg(cfd, MSG_TICK, seq++, buf, TICK_SIZE) < 0) { perror("send"); return; }
                usleep(100000);
            }
            if (send_msg(cfd, MSG_HEARTBEAT, seq++, NULL, 0) < 0) { perror("send"); return; }
            break;
        }
        case MSG_HEARTBEAT:
            if (send_msg(cfd, MSG_HEARTBEAT, seq++, NULL, 0) < 0) return;
            break;
        default:
            send_err(cfd, "unknown type");
            return;
        }
    }
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 9000;

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { perror("socket"); return 1; }

    int on = 1;
    if (setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) < 0) { perror("setsockopt"); return 1; }

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port        = htons((uint16_t)port);

    if (bind(lfd, (struct sockaddr *)&a, sizeof a) < 0) { perror("bind"); return 1; }
    if (listen(lfd, 16) < 0) { perror("listen"); return 1; }
    printf("listening on 127.0.0.1:%d\n", port);

    for (;;) {
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            break;
        }
        puts("client connected");
        serve(cfd);
        close(cfd);
    }
    close(lfd);
    return 0;
}