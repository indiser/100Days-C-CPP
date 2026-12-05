#include "http_parser.hpp"

#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

using namespace std::literals;
using http::Parser;
using http::Result;

static int checks = 0, failures = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { ++failures; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

struct Run {
    Parser p{};
    Result r = Result::NeedMore;
};

static Run whole(std::string_view b)
{
    Run x;
    x.r = x.p.feed(b);
    return x;
}

// 1 byte more each time. Worst-case recv().
static Run split(std::string_view b)
{
    Run x;
    for (std::size_t n = 1; n <= b.size(); ++n) {
        x.r = x.p.feed(b.substr(0, n));
        if (x.r != Result::NeedMore) break;
    }
    return x;
}

/* ---------- compile-time parse. C++ only. ---------- */

constexpr bool compile_time_parse()
{
    constexpr std::string_view raw = "POST /ct HTTP/1.1\r\nHost: a\r\nContent-Length: 2\r\n\r\nhi"sv;
    Parser p;
    if (p.feed(raw) != Result::Ok) return false;
    return p.method().view(raw) == "POST" &&
           p.uri().view(raw) == "/ct" &&
           p.body().view(raw) == "hi" &&
           p.header(raw, "HOST").value_or("") == "a";
}
static_assert(compile_time_parse(), "parser must work in constant expression");

/* ---------- valid ---------- */

static constexpr std::array valid = {
    "GET /index.html?x=1 HTTP/1.1\r\nHost:   example.com  \r\nAccept: */*\r\n\r\n"sv,
    "POST /submit HTTP/1.1\r\nHost: a\r\nContent-Length: 5\r\n\r\nhello"sv,
    "GET / HTTP/1.0\r\n\r\n"sv,
    "PUT /x HTTP/1.1\r\nhOsT: a\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nhi"sv,
    "GET / HTTP/1.1\r\nHost: a\r\nX-Empty:\r\nX-Tab:\tv\t\r\n\r\n"sv,
};

static void test_valid()
{
    for (const auto raw : valid) {
        const Run w = whole(raw);
        const Run s = split(raw);
        CHECK(w.r == Result::Ok);
        CHECK(s.r == Result::Ok);
        CHECK(w.p == s.p);                 // ENTIRE parser state identical
        CHECK(w.p.consumed() == raw.size());
    }

    {   // field-level
        const auto raw = valid[0];
        const Run  w   = whole(raw);
        CHECK(w.p.method().view(raw) == "GET");
        CHECK(w.p.uri().view(raw) == "/index.html?x=1");
        CHECK(w.p.version_minor() == 1);
        CHECK(w.p.headers().size() == 2);
        CHECK(w.p.header(raw, "HOST") == "example.com"sv);   // trimmed, case-insens
        CHECK(w.p.header(raw, "accept") == "*/*"sv);
        CHECK(!w.p.header(raw, "nope").has_value());
    }

    {   // body
        const auto raw = valid[1];
        const Run  w   = whole(raw);
        CHECK(w.p.body().view(raw) == "hello");
        CHECK(w.p.content_length() == 5);

        Parser p;
        CHECK(p.feed(raw.substr(0, raw.size() - 1)) == Result::NeedMore);
        CHECK(p.feed(raw) == Result::Ok);
    }

    {   // empty + tab values
        const auto raw = valid[4];
        const Run  w   = whole(raw);
        CHECK(w.p.header(raw, "x-empty") == ""sv);
        CHECK(w.p.header(raw, "x-tab") == "v"sv);
    }
}

/* ---------- pipelining ---------- */

static void test_pipeline()
{
    const std::string_view two =
        "GET /a HTTP/1.1\r\nHost: h\r\n\r\n"
        "POST /b HTTP/1.1\r\nHost: h\r\nContent-Length: 3\r\n\r\nxyz"sv;

    const Run a = whole(two);
    CHECK(a.r == Result::Ok);
    CHECK(a.p.uri().view(two) == "/a");
    CHECK(a.p.consumed() < two.size());

    const std::string_view rest = two.substr(a.p.consumed());
    const Run b = whole(rest);
    CHECK(b.r == Result::Ok);
    CHECK(b.p.uri().view(rest) == "/b");
    CHECK(b.p.body().view(rest) == "xyz");
}

/* ---------- invalid ---------- */

struct Bad {
    std::string_view raw;
    Result           want;
};

static constexpr std::array bad = {
    Bad{"GET / HTTP/1.1\nHost: a\n\n"sv,                                   Result::BadRequest},       // bare LF
    Bad{"GET / HTTP/1.1\r\nHost : a\r\n\r\n"sv,                            Result::BadRequest},       // space before colon
    Bad{"GET / HTTP/1.1\r\n\r\n"sv,                                        Result::BadRequest},       // no Host
    Bad{"GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n"sv,                  Result::BadRequest},       // dup Host
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nx"sv, Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n"sv, Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n"sv, Result::NotImplemented},
    Bad{"GET / HTTP/1.1\r\nHost: a\r\nX: b\r\n c\r\n\r\n"sv,                Result::BadRequest},       // obs-fold
    Bad{"GET / HTTP/1.1\r\nHost: a\r\nX: b\0c\r\n\r\n"sv,                  Result::BadRequest},       // NUL
    Bad{"GET / HTTP/2.0\r\nHost: a\r\n\r\n"sv,                             Result::Version},
    Bad{"GET / HTTP/1.1x\r\nHost: a\r\n\r\n"sv,                            Result::BadRequest},
    Bad{"GET / FTP/1.1\r\nHost: a\r\n\r\n"sv,                              Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: -1\r\n\r\n"sv,      Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: +5\r\n\r\n"sv,      Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length:\r\n\r\n"sv,         Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 99999999999999999999999\r\n\r\n"sv, Result::BadRequest},
    Bad{"POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 2097152\r\n\r\n"sv, Result::BodyTooLarge},
    Bad{" GET / HTTP/1.1\r\nHost: a\r\n\r\n"sv,                            Result::BadRequest},       // empty method
    Bad{"GET  HTTP/1.1\r\nHost: a\r\n\r\n"sv,                              Result::BadRequest},       // empty URI
    Bad{"GET / HTTP/1.1\r\nHost a\r\n\r\n"sv,                              Result::BadRequest},       // no colon
    Bad{"\r\nGET / HTTP/1.1\r\nHost: a\r\n\r\n"sv,                         Result::BadRequest},       // leading CRLF (strict)
};

static void test_bad()
{
    std::size_t i = 0;
    for (const auto& c : bad) {
        const Run w = whole(c.raw);
        const Run s = split(c.raw);
        if (w.r != c.want || s.r != c.want)
            std::fprintf(stderr, "  bad case %zu: want %d whole %d split %d\n", i,
                         static_cast<int>(c.want), static_cast<int>(w.r), static_cast<int>(s.r));
        CHECK(w.r == c.want);
        CHECK(s.r == c.want);
        CHECK(w.p == s.p);
        CHECK(http::is_error(w.r));
        CHECK(http::status_code(w.r) != 0);
        ++i;
    }
    CHECK(http::status_code(Result::Ok) == 0);
    CHECK(http::status_code(Result::NeedMore) == 0);
    CHECK(http::status_code(Result::UriTooLong) == 414);
}

/* ---------- limits ---------- */

static void test_limits()
{
    {   // incomplete head -> NeedMore, not error
        CHECK(whole("GET / HTTP/1.1\r\nHost: a\r\n"sv).r == Result::NeedMore);
        CHECK(whole(""sv).r == Result::NeedMore);
    }

    {   // URI too long
        std::string b = "GET /";
        b.append(http::kMaxUri + 100, 'a');
        b += " HTTP/1.1\r\nHost: a\r\n\r\n";
        CHECK(whole(b).r == Result::UriTooLong);
        CHECK(split(b).r == Result::UriTooLong);
    }

    {   // too many headers: Host + 64 extra = 65
        std::string b = "GET / HTTP/1.1\r\nHost: a\r\n";
        for (std::size_t i = 0; i < http::kMaxHeaders; ++i)
            b += "X-" + std::to_string(i) + ": v\r\n";
        b += "\r\n";
        CHECK(whole(b).r == Result::HeadersTooLarge);
    }

    {   // exactly 64 headers ok
        std::string b = "GET / HTTP/1.1\r\nHost: a\r\n";
        for (std::size_t i = 0; i + 1 < http::kMaxHeaders; ++i)
            b += "X-" + std::to_string(i) + ": v\r\n";
        b += "\r\n";
        const Run w = whole(b);
        CHECK(w.r == Result::Ok);
        CHECK(w.p.headers().size() == http::kMaxHeaders);
    }

    {   // header block never ends
        std::string b = "GET / HTTP/1.1\r\nHost: a\r\nX: ";
        b.append(http::kMaxHeadBytes + 1000, 'a');
        CHECK(whole(b).r == Result::HeadersTooLarge);
    }

    {   // sticky error
        const auto x = "GET / HTTP/9.9\r\n"sv;
        Parser p;
        CHECK(p.feed(x) == Result::Version);
        CHECK(p.feed(x) == Result::Version);
    }

    {   // buffer moves between feeds: offsets survive
        const std::string src = "GET /moved HTTP/1.1\r\nHost: a\r\n\r\n";
        auto  s1 = std::make_unique<std::string>(src);
        Parser p;
        CHECK(p.feed(std::string_view{*s1}.substr(0, 10)) == Result::NeedMore);
        auto s2 = std::make_unique<std::string>(src);
        s1.reset();                                          // old buffer gone
        CHECK(p.feed(*s2) == Result::Ok);
        CHECK(p.uri().view(*s2) == "/moved");
    }

    {   // reset reuses parser
        Parser p;
        CHECK(p.feed("GET / HTTP/9.9\r\n"sv) == Result::Version);
        p.reset();
        CHECK(p.feed(valid[2]) == Result::Ok);
    }
}

int main()
{
    test_valid();
    test_pipeline();
    test_bad();
    test_limits();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}