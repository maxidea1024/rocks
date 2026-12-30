#include <HttpRequest/HttpRequest.h>

#include <Core/Text/Uri.h>
#include <HttpRequest/HttpSyntax.h>

namespace rocks::http {

namespace {

// "%HH" 한 byte 인코딩의 길이다(원래 1 byte에 2 byte가 늘어난다).
constexpr usize PercentEncodedBytes = 3;
constexpr usize PercentEncodingGrowth = PercentEncodedBytes - 1;
constexpr uint8 FirstPrintableByte = 0x20;
constexpr uint8 DeleteByte = 0x7f;
constexpr uint8 FirstNonAsciiByte = 0x80;

bool NeedsUrlEscape(uint8 byte) noexcept {
    return byte == ' ' || byte >= FirstNonAsciiByte;
}

} // namespace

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

    const usize scheme = HttpSchemeLength(url);
    if (scheme == 0 || length <= scheme) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // authority 뒤에서만 표시용 문자를 이스케이프한다. 구분자와 이미 인코딩된 %HH는 보존한다.
    usize suffix = scheme;
    while (suffix < length && url.Data()[suffix] != '/' && url.Data()[suffix] != '?' &&
           url.Data()[suffix] != '#') {
        ++suffix;
    }

    usize wireLength = length;
    for (usize i = 0; i < length; ++i) {
        const uint8 value = static_cast<uint8>(url.Data()[i]);
        if (value < FirstPrintableByte || value == DeleteByte || (value == ' ' && i < suffix)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (i >= suffix && NeedsUrlEscape(value)) {
            if (limits_.maxUrlBytes - wireLength < PercentEncodingGrowth) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            wireLength += PercentEncodingGrowth;
        }
    }

    if (wireLength == length) {
        return url_.TryAssign(url);
    }

    if (auto valid = url.ValidateUtf8(); !valid) {
        return valid;
    }

    Array<char> wire(allocator_);
    auto bytes = wire.TryAppendUninitialized(wireLength);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    usize offset = 0;
    for (usize i = 0; i < length; ++i) {
        if (i >= suffix && NeedsUrlEscape(static_cast<uint8>(url.Data()[i]))) {
            auto encoded = TryPercentEncode(url.SliceBytes(i, 1),
                                            bytes.Value().Slice(offset, PercentEncodedBytes));
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            offset += encoded.Value();
        } else {
            bytes.Value()[offset++] = url.Data()[i];
        }
    }

    return url_.TryAssign({wire.Data(), wire.Size()});
}

Result<void> HttpRequest::TrySetMethod(StringView method) noexcept {
    const usize length = method.ByteCount();
    if (length > limits_.maxMethodBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (length == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsToken(method)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
