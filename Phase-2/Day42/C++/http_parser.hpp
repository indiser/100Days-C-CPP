#pragma once

/*
 * Incremental HTTP/1.1 request parser (RFC 9112). C++20, header-only.
 * Same state machine as the C version. What C++ buys here:
 *   - std::string_view slices, no (ptr,len) pairs to mismatch
 *   - enum class, no int/enum mixups
 *   - std::optional instead of out-params
 *   - std::array headers, std::span view, no manual count bugs
 *   - constexpr: parser runs at compile time (see static_assert in test)
 *   - defaulted operator==: whole-vs-split test compares ENTIRE parser state
 *
 * Usage: caller owns ONE growing buffer from byte 0. After each recv():
 *     auto r = parser.feed(std::string_view{buf, total_len});
 * Parser keeps (offset,len) slices, not pointers: realloc of buf is safe.
 * Resolve a slice only against the same logical buffer: slice.view(buf).
 *
 * Not supported: Transfer-Encoding (chunked) -> NotImplemented (501).
 * Strict: bare LF, obs-fold, space before colon, leading CRLF -> BadRequest.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace http {

inline constexpr std::size_t kMaxMethod    = 16;
inline constexpr std::size_t kMaxUri       = 8192;
inline constexpr std::size_t kMaxHeaders   = 64;
inline constexpr std::size_t kMaxHeadBytes = 65536;
inline constexpr std::size_t kMaxBody      = std::size_t{1} << 20;

enum class Result : std::uint8_t {
    Ok,              // full request (head + body) parsed
    NeedMore,        // feed more bytes
    BadRequest,      // 400
    BodyTooLarge,    // 413
    UriTooLong,      // 414
    HeadersTooLarge, // 431
    NotImplemented,  // 501
    Version          // 505
};

[[nodiscard]] constexpr bool is_error(Result r) noexcept { return r >= Result::BadRequest; }

[[nodiscard]] constexpr int status_code(Result r) noexcept
{
    switch (r) {
    case Result::BadRequest:      return 400;
    case Result::BodyTooLarge:    return 413;
    case Result::UriTooLong:      return 414;
    case Result::HeadersTooLarge: return 431;
    case Result::NotImplemented:  return 501;
    case Result::Version:         return 505;
    case Result::Ok:
    case Result::NeedMore:        return 0;
    }
    return 0;
}

enum class State : std::uint8_t {
    Method, Uri, Version, VersionLf,
    HdrStart, HdrName, HdrOws, HdrValue, HdrLf,
    EndLf, Body, Done, Error
};

struct Slice {
    std::size_t off{};
    std::size_t len{};

    [[nodiscard]] constexpr std::string_view view(std::string_view buf) const noexcept
    {
        return buf.substr(off, len);
    }
    friend constexpr bool operator==(const Slice&, const Slice&) = default;
};

struct Header {
    Slice name{};
    Slice value{};
    friend constexpr bool operator==(const Header&, const Header&) = default;
};

namespace detail {

constexpr bool is_digit(unsigned char c) noexcept { return c >= '0' && c <= '9'; }

// RFC 9110 tchar: legal in method and header-name
constexpr bool is_tchar(unsigned char c) noexcept
{
    if (is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
        return true;
    constexpr std::string_view extra = "!#$%&'*+-.^_`|~";
    return extra.find(static_cast<char>(c)) != std::string_view::npos;
}

constexpr char lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
}

constexpr bool ieq(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

// digits only. no sign, no space, no overflow.
constexpr std::optional<std::size_t> parse_size(std::string_view s) noexcept
{
    if (s.empty()) return std::nullopt;
    std::size_t v = 0;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (!is_digit(c)) return std::nullopt;
        const auto d = static_cast<std::size_t>(c - '0');
        if (v > (std::numeric_limits<std::size_t>::max() - d) / 10) return std::nullopt;
        v = v * 10 + d;
    }
    return v;
}

} // namespace detail

class Parser {
public:
    // buf = whole request so far, from byte 0.
    [[nodiscard]] constexpr Result feed(std::string_view buf) noexcept;

    constexpr void reset() noexcept { *this = Parser{}; }

    [[nodiscard]] constexpr bool        done() const noexcept           { return state_ == State::Done; }
    [[nodiscard]] constexpr std::size_t consumed() const noexcept       { return pos_; } // after Ok: request size (pipelining)
    [[nodiscard]] constexpr Slice       method() const noexcept         { return method_; }
    [[nodiscard]] constexpr Slice       uri() const noexcept            { return uri_; }
    [[nodiscard]] constexpr Slice       body() const noexcept           { return body_; }
    [[nodiscard]] constexpr int         version_minor() const noexcept  { return ver_minor_; }
    [[nodiscard]] constexpr std::size_t content_length() const noexcept { return content_length_; }

    [[nodiscard]] constexpr std::span<const Header> headers() const noexcept
    {
        return {headers_.data(), nheaders_};
    }

    // case-insensitive name lookup, first match
    [[nodiscard]] constexpr std::optional<std::string_view>
    header(std::string_view buf, std::string_view name) const noexcept
    {
        for (const Header& h : headers())
            if (detail::ieq(h.name.view(buf), name)) return h.value.view(buf);
        return std::nullopt;
    }

    friend constexpr bool operator==(const Parser&, const Parser&) = default;

private:
    constexpr Result fail(Result r) noexcept
    {
        state_ = State::Error;
        err_   = r;
        return r;
    }

    // Called once at blank line. Body framing + request-smuggling rules live here.
    constexpr Result finish_headers(std::string_view buf) noexcept
    {
        bool        have_cl = false, have_te = false;
        int         nhost   = 0;
        std::size_t cl      = 0;

        for (const Header& h : headers()) {
            const std::string_view name = h.name.view(buf);
            if (detail::ieq(name, "content-length")) {
                const auto v = detail::parse_size(h.value.view(buf));
                if (!v)                    return Result::BadRequest;
                if (have_cl && *v != cl)   return Result::BadRequest; // conflicting CL
                have_cl = true;
                cl      = *v;
            } else if (detail::ieq(name, "transfer-encoding")) {
                have_te = true;
            } else if (detail::ieq(name, "host")) {
                ++nhost;
            }
        }

        if (have_te)
            return have_cl ? Result::BadRequest       // CL+TE = smuggling vector
                           : Result::NotImplemented;  // chunked not done
        if (ver_minor_ == 1 && nhost != 1)
            return Result::BadRequest;                // 1.1: exactly one Host
        if (cl > kMaxBody)
            return Result::BodyTooLarge;

        content_length_ = cl;
        return Result::Ok;
    }

    State       state_ = State::Method;
    Result      err_   = Result::Ok;
    std::size_t pos_       = 0;
    std::size_t tok_start_ = 0;

    Slice method_{};
    Slice uri_{};
    Slice body_{};
    int   ver_minor_ = 0;

    std::array<Header, kMaxHeaders> headers_{};
    std::size_t nheaders_       = 0;
    std::size_t content_length_ = 0;
};

constexpr Result Parser::feed(std::string_view buf) noexcept
{
    if (state_ == State::Done)  return Result::Ok;
    if (state_ == State::Error) return err_;

    const std::size_t len = buf.size();

    while (state_ != State::Body && pos_ < len) {
        const auto c = static_cast<unsigned char>(buf[pos_]);

        if (pos_ >= kMaxHeadBytes)
            return fail(Result::HeadersTooLarge);

        switch (state_) {

        case State::Method:
            if (c == ' ') {
                if (pos_ == 0) return fail(Result::BadRequest);
                method_    = {0, pos_};
                tok_start_ = pos_ + 1;
                state_     = State::Uri;
            } else if (!detail::is_tchar(c) || pos_ >= kMaxMethod) {
                return fail(Result::BadRequest);
            }
            break;

        case State::Uri:
            if (c == ' ') {
                if (pos_ == tok_start_) return fail(Result::BadRequest);
                uri_       = {tok_start_, pos_ - tok_start_};
                tok_start_ = pos_ + 1;
                state_     = State::Version;
            } else if (c < 0x21 || c > 0x7e) {
                return fail(Result::BadRequest);
            } else if (pos_ - tok_start_ >= kMaxUri) {
                return fail(Result::UriTooLong);
            }
            break;

        case State::Version:
            if (c == '\r') {
                const std::string_view v = buf.substr(tok_start_, pos_ - tok_start_);
                if (v.size() != 8 || !v.starts_with("HTTP/") ||
                    !detail::is_digit(static_cast<unsigned char>(v[5])) || v[6] != '.' ||
                    !detail::is_digit(static_cast<unsigned char>(v[7])))
                    return fail(Result::BadRequest);
                if (v[5] != '1' || (v[7] != '0' && v[7] != '1'))
                    return fail(Result::Version);
                ver_minor_ = v[7] - '0';
                state_     = State::VersionLf;
            } else if (pos_ - tok_start_ >= 8) {
                return fail(Result::BadRequest);
            }
            break;

        case State::VersionLf:
            if (c != '\n') return fail(Result::BadRequest);
            state_ = State::HdrStart;
            break;

        case State::HdrStart:
            if (c == '\r') {
                state_ = State::EndLf;
            } else if (detail::is_tchar(c)) {   // SP/HT here = obs-fold -> rejected
                if (nheaders_ >= kMaxHeaders)
                    return fail(Result::HeadersTooLarge);
                headers_[nheaders_].name.off = pos_;
                state_ = State::HdrName;
            } else {
                return fail(Result::BadRequest);
            }
            break;

        case State::HdrName:
            if (c == ':') {
                Header& h  = headers_[nheaders_];
                h.name.len = pos_ - h.name.off;
                state_     = State::HdrOws;
            } else if (!detail::is_tchar(c)) {  // space before colon lands here
                return fail(Result::BadRequest);
            }
            break;

        case State::HdrOws:
            if (c == ' ' || c == '\t') break;
            headers_[nheaders_].value.off = pos_;
            state_ = State::HdrValue;
            continue;                           // reprocess this byte, no ++pos_

        case State::HdrValue:
            if (c == '\r') {
                Header&     h   = headers_[nheaders_];
                std::size_t end = pos_;
                while (end > h.value.off && (buf[end - 1] == ' ' || buf[end - 1] == '\t'))
                    --end;
                h.value.len = end - h.value.off;
                ++nheaders_;
                state_ = State::HdrLf;
            } else if ((c < 0x20 && c != '\t') || c == 0x7f) {
                return fail(Result::BadRequest); // NUL, bare LF, other CTL
            }
            break;

        case State::HdrLf:
            if (c != '\n') return fail(Result::BadRequest);
            state_ = State::HdrStart;
            break;

        case State::EndLf: {
            if (c != '\n') return fail(Result::BadRequest);
            const Result r = finish_headers(buf);
            if (r != Result::Ok) return fail(r);
            body_.off = pos_ + 1;
            state_    = State::Body;
            break;
        }

        case State::Body:
        case State::Done:
        case State::Error:
            break;
        }
        ++pos_;
    }

    if (state_ == State::Body) {
        if (len < body_.off) return Result::NeedMore;
        if (len - body_.off >= content_length_) {
            body_.len = content_length_;
            pos_      = body_.off + content_length_;
            state_    = State::Done;
            return Result::Ok;
        }
    }
    return Result::NeedMore;
}

} // namespace http