#include <HttpRequest/HttpRequest.h>

#include "HttpSyntax.h"

namespace rocks::http {

HttpRequest::HttpRequest(Allocator& allocator, HttpRequestLimits limits) noexcept
    : allocator_(allocator), limits_(limits), url_(allocator), method_(allocator), body_(allocator),
      headers_(allocator, limits.headers) {
}

HttpRequest::HttpRequest(HttpRequest&& other) noexcept
    : allocator_(other.allocator_), limits_(other.limits_), url_(Move(other.url_)),
      method_(Move(other.method_)), body_(Move(other.body_)), headers_(Move(other.headers_)) {
}

Result<void> HttpRequest::TrySetUrl(StringView url) noexcept {
    const usize length = url.ByteCount();
    if (length > limits_.maxUrlBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const bool http = url.StartsWith("http://", StringComparison::IgnoreAsciiCase) && length > 7;
    const bool https = url.StartsWith("https://", StringComparison::IgnoreAsciiCase) && length > 8;
    if (!http && !https) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (char byte : url) {
        const uint8 value = static_cast<uint8>(byte);
        if (value <= 0x20 || value == 0x7f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return url_.TryAssign(url);
}

Result<void> HttpRequest::TrySetMethod(StringView method) noexcept {
    const usize length = method.ByteCount();
    if (length > limits_.maxMethodBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (length == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (char byte : method) {
        if (!detail::IsTokenByte(static_cast<uint8>(byte))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return method_.TryAssign(method);
}

Result<void> HttpRequest::TrySetBody(Span<const uint8> body) noexcept {
    if (body.Size() > limits_.maxBodyBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<uint8> replacement(allocator_);
    auto result = replacement.TryAppend(body);
    if (result) {
        body_ = Move(replacement);
    }

    return result;
}

StringView HttpRequest::Url() const noexcept {
    return url_.View();
}

StringView HttpRequest::Method() const noexcept {
    return method_.IsEmpty() ? StringView("GET") : method_.View();
}

Span<const uint8> HttpRequest::Body() const noexcept {
    return body_.View();
}

HttpHeaders& HttpRequest::Headers() noexcept {
    return headers_;
}

const HttpHeaders& HttpRequest::Headers() const noexcept {
    return headers_;
}

} // namespace rocks::http
