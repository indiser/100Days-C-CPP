#include "http_parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

static http_result run_whole(http_parser *p, const char *buf, size_t len)
{
    http_parser_init(p);
    return http_parser_feed(p, buf, len);
}

/* Feed 1 byte more each time, like worst-case recv(). */
static http_result run_split(http_parser *p, const char *buf, size_t len)
{
    http_result r = HTTP_NEED_MORE;
    http_parser_init(p);
    for (size_t n = 1; n <= len; n++) {
        r = http_parser_feed(p, buf, n);
        if (r != HTTP_NEED_MORE) break;
    }
    return r;
}

static int same_slice(http_slice a, http_slice b) { return a.off == b.off && a.len == b.len; }

static int same_parse(const http_parser *a, const http_parser *b)
{
    if (a->pos != b->pos || a->nheaders != b->nheaders ||
        a->content_length != b->content_length || a->ver_minor != b->ver_minor ||
        !same_slice(a->method, b->method) || !same_slice(a->uri, b->uri) ||
        !same_slice(a->body, b->body))
        return 0;
    for (size_t i = 0; i < a->nheaders; i++)
        if (!same_slice(a->headers[i].name, b->headers[i].name) ||
            !same_slice(a->headers[i].value, b->headers[i].value))
            return 0;
    return 1;
}

/* ---------- valid requests ---------- */

typedef struct { const char *raw; size_t len; } raw_t;
#define RAW(s) { s, sizeof(s) - 1 }

static const raw_t valid[] = {
    RAW("GET /index.html?x=1 HTTP/1.1\r\nHost:   example.com  \r\nAccept: */*\r\n\r\n"),
    RAW("POST /submit HTTP/1.1\r\nHost: a\r\nContent-Length: 5\r\n\r\nhello"),
    RAW("GET / HTTP/1.0\r\n\r\n"),
    RAW("PUT /x HTTP/1.1\r\nhOsT: a\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nhi"),
    RAW("GET / HTTP/1.1\r\nHost: a\r\nX-Empty:\r\nX-Tab:\tv\t\r\n\r\n"),
};

static void test_valid(void)
{
    for (size_t i = 0; i < sizeof valid / sizeof valid[0]; i++) {
        http_parser w, s;
        http_result rw = run_whole(&w, valid[i].raw, valid[i].len);
        http_result rs = run_split(&s, valid[i].raw, valid[i].len);
        CHECK(rw == HTTP_OK);
        CHECK(rs == HTTP_OK);
        CHECK(same_parse(&w, &s));
        CHECK(w.pos == valid[i].len);
    }

    /* field-level checks on case 0 */
    {
        http_parser p;
        http_slice v;
        const char *b = valid[0].raw;
        CHECK(run_whole(&p, b, valid[0].len) == HTTP_OK);
        CHECK(http_slice_eq(b, p.method, "GET"));
        CHECK(http_slice_eq(b, p.uri, "/index.html?x=1"));
        CHECK(p.ver_minor == 1);
        CHECK(p.nheaders == 2);
        CHECK(http_header_get(&p, b, "HOST", &v) && http_slice_eq(b, v, "example.com")); /* trimmed */
        CHECK(http_header_get(&p, b, "accept", &v) && http_slice_eq(b, v, "*/*"));
        CHECK(!http_header_get(&p, b, "nope", &v));
    }

    /* body */
    {
        http_parser p;
        const char *b = valid[1].raw;
        CHECK(run_whole(&p, b, valid[1].len) == HTTP_OK);
        CHECK(http_slice_eq(b, p.body, "hello"));
        CHECK(p.content_length == 5);
        /* body incomplete -> NEED_MORE, then complete */
        http_parser_init(&p);
        CHECK(http_parser_feed(&p, b, valid[1].len - 1) == HTTP_NEED_MORE);
        CHECK(http_parser_feed(&p, b, valid[1].len) == HTTP_OK);
    }

    /* empty header value */
    {
        http_parser p;
        http_slice v;
        const char *b = valid[4].raw;
        CHECK(run_whole(&p, b, valid[4].len) == HTTP_OK);
        CHECK(http_header_get(&p, b, "x-empty", &v) && v.len == 0);
        CHECK(http_header_get(&p, b, "x-tab", &v) && http_slice_eq(b, v, "v"));
    }
}

/* ---------- pipelining: pos tells caller where next request starts ---------- */

static void test_pipeline(void)
{
    static const char two[] =
        "GET /a HTTP/1.1\r\nHost: h\r\n\r\n"
        "POST /b HTTP/1.1\r\nHost: h\r\nContent-Length: 3\r\n\r\nxyz";
    size_t total = sizeof two - 1;
    http_parser p, q;

    CHECK(run_whole(&p, two, total) == HTTP_OK);
    CHECK(http_slice_eq(two, p.uri, "/a"));
    CHECK(p.pos < total);
    CHECK(run_whole(&q, two + p.pos, total - p.pos) == HTTP_OK);
    CHECK(http_slice_eq(two + p.pos, q.uri, "/b"));
    CHECK(http_slice_eq(two + p.pos, q.body, "xyz"));
}

/* ---------- invalid requests ---------- */

typedef struct { const char *raw; size_t len; http_result want; } bad_t;
#define BAD(s, code) { s, sizeof(s) - 1, code }

static const bad_t bad[] = {
    BAD("GET / HTTP/1.1\nHost: a\n\n",                                   HTTP_ERR_BAD_REQUEST),       /* bare LF */
    BAD("GET / HTTP/1.1\r\nHost : a\r\n\r\n",                            HTTP_ERR_BAD_REQUEST),       /* space before colon */
    BAD("GET / HTTP/1.1\r\n\r\n",                                        HTTP_ERR_BAD_REQUEST),       /* no Host */
    BAD("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n",                  HTTP_ERR_BAD_REQUEST),       /* dup Host */
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nx", HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n", HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n", HTTP_ERR_NOT_IMPLEMENTED),
    BAD("GET / HTTP/1.1\r\nHost: a\r\nX: b\r\n c\r\n\r\n",                HTTP_ERR_BAD_REQUEST),       /* obs-fold */
    BAD("GET / HTTP/1.1\r\nHost: a\r\nX: b\0c\r\n\r\n",                  HTTP_ERR_BAD_REQUEST),       /* NUL */
    BAD("GET / HTTP/2.0\r\nHost: a\r\n\r\n",                             HTTP_ERR_VERSION),
    BAD("GET / HTTP/1.1x\r\nHost: a\r\n\r\n",                            HTTP_ERR_BAD_REQUEST),
    BAD("GET / FTP/1.1\r\nHost: a\r\n\r\n",                              HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: -1\r\n\r\n",      HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: +5\r\n\r\n",      HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length:\r\n\r\n",         HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 99999999999999999999999\r\n\r\n", HTTP_ERR_BAD_REQUEST),
    BAD("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 2097152\r\n\r\n", HTTP_ERR_BODY_TOO_LARGE),
    BAD(" GET / HTTP/1.1\r\nHost: a\r\n\r\n",                            HTTP_ERR_BAD_REQUEST),       /* empty method */
    BAD("GET  HTTP/1.1\r\nHost: a\r\n\r\n",                              HTTP_ERR_BAD_REQUEST),       /* empty URI */
    BAD("GET / HTTP/1.1\r\nHost a\r\n\r\n",                              HTTP_ERR_BAD_REQUEST),       /* no colon */
    BAD("\r\nGET / HTTP/1.1\r\nHost: a\r\n\r\n",                         HTTP_ERR_BAD_REQUEST),       /* leading CRLF (strict) */
};

static void test_bad(void)
{
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        http_parser w, s;
        http_result rw = run_whole(&w, bad[i].raw, bad[i].len);
        http_result rs = run_split(&s, bad[i].raw, bad[i].len);
        if (rw != bad[i].want || rs != bad[i].want)
            fprintf(stderr, "  bad case %zu: want %d whole %d split %d\n", i, bad[i].want, rw, rs);
        CHECK(rw == bad[i].want);
        CHECK(rs == bad[i].want);
        CHECK(http_error_status(rw) != 0);
    }
}

/* ---------- limits ---------- */

static void test_limits(void)
{
    http_parser p;
    char *b;
    size_t n;

    /* incomplete head -> NEED_MORE, not error */
    {
        static const char part[] = "GET / HTTP/1.1\r\nHost: a\r\n";
        CHECK(run_whole(&p, part, sizeof part - 1) == HTTP_NEED_MORE);
        CHECK(run_whole(&p, "", 0) == HTTP_NEED_MORE);
    }

    /* URI too long */
    n = HTTP_MAX_URI + 100;
    b = malloc(n + 64);
    {
        static const char tail[] = " HTTP/1.1\r\nHost: a\r\n\r\n";
        memcpy(b, "GET /", 5);
        memset(b + 5, 'a', n);
        memcpy(b + 5 + n, tail, sizeof tail - 1);
        CHECK(run_whole(&p, b, 5 + n + sizeof tail - 1) == HTTP_ERR_URI_TOO_LONG);
    }
    free(b);

    /* too many headers: Host + 64 extra = 65 */
    b = malloc(8192);
    n = (size_t)snprintf(b, 8192, "GET / HTTP/1.1\r\nHost: a\r\n");
    for (int i = 0; i < HTTP_MAX_HEADERS; i++)
        n += (size_t)snprintf(b + n, 8192 - n, "X-%d: v\r\n", i);
    n += (size_t)snprintf(b + n, 8192 - n, "\r\n");
    CHECK(run_whole(&p, b, n) == HTTP_ERR_HEADERS_TOO_LARGE);
    free(b);

    /* header block never ends */
    n = HTTP_MAX_HEAD_BYTES + 1000;
    b = malloc(n + 64);
    n = (size_t)snprintf(b, 64, "GET / HTTP/1.1\r\nHost: a\r\nX: ");
    memset(b + n, 'a', HTTP_MAX_HEAD_BYTES + 1000);
    CHECK(run_whole(&p, b, n + HTTP_MAX_HEAD_BYTES + 1000) == HTTP_ERR_HEADERS_TOO_LARGE);
    free(b);

    /* sticky error: feed after error returns same error */
    {
        static const char x[] = "GET / HTTP/9.9\r\n";
        CHECK(run_whole(&p, x, sizeof x - 1) == HTTP_ERR_VERSION);
        CHECK(http_parser_feed(&p, x, sizeof x - 1) == HTTP_ERR_VERSION);
    }

    /* realloc safety: offsets survive buffer move */
    {
        static const char r[] = "GET /moved HTTP/1.1\r\nHost: a\r\n\r\n";
        size_t rl = sizeof r - 1;
        char *b1 = malloc(rl), *b2;
        memcpy(b1, r, rl);
        http_parser_init(&p);
        CHECK(http_parser_feed(&p, b1, 10) == HTTP_NEED_MORE);
        b2 = malloc(rl);
        memcpy(b2, r, rl);
        free(b1);
        CHECK(http_parser_feed(&p, b2, rl) == HTTP_OK);
        CHECK(http_slice_eq(b2, p.uri, "/moved"));
        free(b2);
    }
}

int main(void)
{
    test_valid();
    test_pipeline();
    test_bad();
    test_limits();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}