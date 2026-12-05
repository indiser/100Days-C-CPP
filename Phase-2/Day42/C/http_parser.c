#include "http_parser.h"

#include <stdint.h>
#include <string.h>

#define FAIL(code) do { p->state = HTTP_S_ERR; p->err = (code); return (code); } while (0)

static int is_digit(unsigned char c) { return c >= '0' && c <= '9'; }

/* RFC 9110 tchar: legal in method and header-name */
static int is_tchar(unsigned char c)
{
    if (is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
        return 1;
    return c != 0 && strchr("!#$%&'*+-.^_`|~", c) != NULL;
}

static unsigned char lower(unsigned char c)
{
    return (unsigned char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
}

static int slice_ieq(const char *buf, http_slice s, const char *lit)
{
    size_t n = strlen(lit);
    if (s.len != n) return 0;
    for (size_t i = 0; i < n; i++)
        if (lower((unsigned char)buf[s.off + i]) != lower((unsigned char)lit[i]))
            return 0;
    return 1;
}

/* digits only. no sign, no space, no overflow. */
static int parse_size(const char *buf, http_slice s, size_t *out)
{
    size_t v = 0;
    if (s.len == 0) return 0;
    for (size_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)buf[s.off + i];
        if (!is_digit(c)) return 0;
        size_t d = (size_t)(c - '0');
        if (v > (SIZE_MAX - d) / 10) return 0;
        v = v * 10 + d;
    }
    *out = v;
    return 1;
}

/* Called once at blank line. Decide body framing. Request-smuggling rules live here. */
static http_result finish_headers(http_parser *p, const char *buf)
{
    int    have_cl = 0, have_te = 0, nhost = 0;
    size_t cl = 0;

    for (size_t i = 0; i < p->nheaders; i++) {
        const http_header *h = &p->headers[i];
        if (slice_ieq(buf, h->name, "content-length")) {
            size_t v;
            if (!parse_size(buf, h->value, &v)) return HTTP_ERR_BAD_REQUEST;
            if (have_cl && v != cl)             return HTTP_ERR_BAD_REQUEST; /* conflicting CL */
            have_cl = 1;
            cl = v;
        } else if (slice_ieq(buf, h->name, "transfer-encoding")) {
            have_te = 1;
        } else if (slice_ieq(buf, h->name, "host")) {
            nhost++;
        }
    }

    if (have_te)
        return have_cl ? HTTP_ERR_BAD_REQUEST        /* CL+TE = smuggling vector */
                       : HTTP_ERR_NOT_IMPLEMENTED;   /* chunked not done */
    if (p->ver_minor == 1 && nhost != 1)
        return HTTP_ERR_BAD_REQUEST;                 /* 1.1: exactly one Host */
    if (cl > HTTP_MAX_BODY)
        return HTTP_ERR_BODY_TOO_LARGE;

    p->content_length = cl;
    return HTTP_OK;
}

void http_parser_init(http_parser *p)
{
    memset(p, 0, sizeof *p);
    p->state = HTTP_S_METHOD;
    p->err = HTTP_OK;
}

http_result http_parser_feed(http_parser *p, const char *buf, size_t len)
{
    if (p->state == HTTP_S_DONE) return HTTP_OK;
    if (p->state == HTTP_S_ERR)  return p->err;

    while (p->state != HTTP_S_BODY && p->pos < len) {
        unsigned char c = (unsigned char)buf[p->pos];

        if (p->pos >= HTTP_MAX_HEAD_BYTES)
            FAIL(HTTP_ERR_HEADERS_TOO_LARGE);

        switch (p->state) {

        case HTTP_S_METHOD:
            if (c == ' ') {
                if (p->pos == 0) FAIL(HTTP_ERR_BAD_REQUEST);
                p->method.off = 0;
                p->method.len = p->pos;
                p->tok_start  = p->pos + 1;
                p->state      = HTTP_S_URI;
            } else if (!is_tchar(c) || p->pos >= HTTP_MAX_METHOD) {
                FAIL(HTTP_ERR_BAD_REQUEST);
            }
            break;

        case HTTP_S_URI:
            if (c == ' ') {
                if (p->pos == p->tok_start) FAIL(HTTP_ERR_BAD_REQUEST);
                p->uri.off   = p->tok_start;
                p->uri.len   = p->pos - p->tok_start;
                p->tok_start = p->pos + 1;
                p->state     = HTTP_S_VERSION;
            } else if (c < 0x21 || c > 0x7e) {
                FAIL(HTTP_ERR_BAD_REQUEST);
            } else if (p->pos - p->tok_start >= HTTP_MAX_URI) {
                FAIL(HTTP_ERR_URI_TOO_LONG);
            }
            break;

        case HTTP_S_VERSION:
            if (c == '\r') {
                const char *v = buf + p->tok_start;
                if (p->pos - p->tok_start != 8 || memcmp(v, "HTTP/", 5) != 0 ||
                    !is_digit((unsigned char)v[5]) || v[6] != '.' ||
                    !is_digit((unsigned char)v[7]))
                    FAIL(HTTP_ERR_BAD_REQUEST);
                if (v[5] != '1' || (v[7] != '0' && v[7] != '1'))
                    FAIL(HTTP_ERR_VERSION);
                p->ver_minor = v[7] - '0';
                p->state     = HTTP_S_VERSION_LF;
            } else if (p->pos - p->tok_start >= 8) {
                FAIL(HTTP_ERR_BAD_REQUEST);
            }
            break;

        case HTTP_S_VERSION_LF:
            if (c != '\n') FAIL(HTTP_ERR_BAD_REQUEST);
            p->state = HTTP_S_HDR_START;
            break;

        case HTTP_S_HDR_START:
            if (c == '\r') {
                p->state = HTTP_S_END_LF;
            } else if (is_tchar(c)) {       /* SP/HT here = obs-fold -> rejected */
                if (p->nheaders >= HTTP_MAX_HEADERS)
                    FAIL(HTTP_ERR_HEADERS_TOO_LARGE);
                p->headers[p->nheaders].name.off = p->pos;
                p->state = HTTP_S_HDR_NAME;
            } else {
                FAIL(HTTP_ERR_BAD_REQUEST);
            }
            break;

        case HTTP_S_HDR_NAME:
            if (c == ':') {
                http_header *h = &p->headers[p->nheaders];
                h->name.len = p->pos - h->name.off;
                p->state = HTTP_S_HDR_OWS;
            } else if (!is_tchar(c)) {      /* space before colon lands here */
                FAIL(HTTP_ERR_BAD_REQUEST);
            }
            break;

        case HTTP_S_HDR_OWS:
            if (c == ' ' || c == '\t') break;
            p->headers[p->nheaders].value.off = p->pos;
            p->state = HTTP_S_HDR_VALUE;
            continue;                       /* reprocess this byte, no pos++ */

        case HTTP_S_HDR_VALUE:
            if (c == '\r') {
                http_header *h = &p->headers[p->nheaders];
                size_t end = p->pos;
                while (end > h->value.off &&
                       (buf[end - 1] == ' ' || buf[end - 1] == '\t'))
                    end--;
                h->value.len = end - h->value.off;
                p->nheaders++;
                p->state = HTTP_S_HDR_LF;
            } else if ((c < 0x20 && c != '\t') || c == 0x7f) {
                FAIL(HTTP_ERR_BAD_REQUEST); /* NUL, bare LF, other CTL */
            }
            break;

        case HTTP_S_HDR_LF:
            if (c != '\n') FAIL(HTTP_ERR_BAD_REQUEST);
            p->state = HTTP_S_HDR_START;
            break;

        case HTTP_S_END_LF: {
            http_result r;
            if (c != '\n') FAIL(HTTP_ERR_BAD_REQUEST);
            r = finish_headers(p, buf);
            if (r != HTTP_OK) FAIL(r);
            p->body.off = p->pos + 1;
            p->state    = HTTP_S_BODY;
            break;
        }

        case HTTP_S_BODY:
        case HTTP_S_DONE:
        case HTTP_S_ERR:
            break;
        }
        p->pos++;
    }

    if (p->state == HTTP_S_BODY) {
        if (len < p->body.off) return HTTP_NEED_MORE;
        if (len - p->body.off >= p->content_length) {
            p->body.len = p->content_length;
            p->pos      = p->body.off + p->content_length;
            p->state    = HTTP_S_DONE;
            return HTTP_OK;
        }
    }
    return HTTP_NEED_MORE;
}

int http_error_status(http_result r)
{
    switch (r) {
    case HTTP_ERR_BAD_REQUEST:       return 400;
    case HTTP_ERR_BODY_TOO_LARGE:    return 413;
    case HTTP_ERR_URI_TOO_LONG:      return 414;
    case HTTP_ERR_HEADERS_TOO_LARGE: return 431;
    case HTTP_ERR_NOT_IMPLEMENTED:   return 501;
    case HTTP_ERR_VERSION:           return 505;
    default:                         return 0;
    }
}

int http_slice_eq(const char *buf, http_slice s, const char *lit)
{
    return strlen(lit) == s.len && memcmp(buf + s.off, lit, s.len) == 0;
}

int http_header_get(const http_parser *p, const char *buf,
                    const char *name, http_slice *out)
{
    for (size_t i = 0; i < p->nheaders; i++) {
        if (slice_ieq(buf, p->headers[i].name, name)) {
            *out = p->headers[i].value;
            return 1;
        }
    }
    return 0;
}