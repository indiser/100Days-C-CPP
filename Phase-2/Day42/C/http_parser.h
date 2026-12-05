#ifndef HTTP_PARSER_H
#define HTTP_PARSER_H

/*
 * Incremental HTTP/1.1 request parser (RFC 9112), byte-driven state machine.
 *
 * Usage: caller owns ONE growing buffer holding the request from byte 0.
 * Each time recv() adds bytes, call http_parser_feed(p, buf, total_len_so_far).
 * Parser resumes at p->pos. Never re-scans.
 *
 * Zero-copy: tokens stored as (offset,len) into caller buffer, NOT pointers.
 * Safe if caller realloc()s buffer between feeds.
 *
 * Not supported: Transfer-Encoding (chunked) -> 501. Do on Day 43 if you want.
 * Strict: bare LF, obs-fold, space before colon, leading CRLF all rejected.
 */

#include <stddef.h>

#define HTTP_MAX_METHOD      16
#define HTTP_MAX_URI         8192
#define HTTP_MAX_HEADERS     64
#define HTTP_MAX_HEAD_BYTES  65536
#define HTTP_MAX_BODY        ((size_t)1 << 20)

typedef enum {
    HTTP_OK = 0,                /* full request (head + body) parsed */
    HTTP_NEED_MORE,             /* feed more bytes */
    HTTP_ERR_BAD_REQUEST,       /* 400 */
    HTTP_ERR_BODY_TOO_LARGE,    /* 413 */
    HTTP_ERR_URI_TOO_LONG,      /* 414 */
    HTTP_ERR_HEADERS_TOO_LARGE, /* 431 */
    HTTP_ERR_NOT_IMPLEMENTED,   /* 501 */
    HTTP_ERR_VERSION            /* 505 */
} http_result;

typedef enum {
    HTTP_S_METHOD,
    HTTP_S_URI,
    HTTP_S_VERSION,
    HTTP_S_VERSION_LF,
    HTTP_S_HDR_START,
    HTTP_S_HDR_NAME,
    HTTP_S_HDR_OWS,
    HTTP_S_HDR_VALUE,
    HTTP_S_HDR_LF,
    HTTP_S_END_LF,
    HTTP_S_BODY,
    HTTP_S_DONE,
    HTTP_S_ERR
} http_state;

typedef struct { size_t off, len; } http_slice;
typedef struct { http_slice name, value; } http_header;

typedef struct {
    http_state  state;
    http_result err;
    size_t      pos;            /* bytes consumed. After HTTP_OK = request size (pipelining) */
    size_t      tok_start;

    http_slice  method;
    http_slice  uri;
    int         ver_minor;      /* 0 or 1 */

    http_header headers[HTTP_MAX_HEADERS];
    size_t      nheaders;

    size_t      content_length;
    http_slice  body;
} http_parser;

void        http_parser_init(http_parser *p);
http_result http_parser_feed(http_parser *p, const char *buf, size_t len);

/* HTTP status code to send for an error result. 0 if not an error. */
int         http_error_status(http_result r);

/* case-sensitive compare of slice against C string */
int         http_slice_eq(const char *buf, http_slice s, const char *lit);

/* case-insensitive header lookup. returns 1 + fills *out on first match. */
int         http_header_get(const http_parser *p, const char *buf,
                            const char *name, http_slice *out);

#endif