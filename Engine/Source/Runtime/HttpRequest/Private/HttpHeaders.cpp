#include <HttpRequest/HttpHeaders.h>

#include "HttpSyntax.h"

namespace rocks::http {

HttpHeaders::HttpHeaders(Allocator& allocator, HttpHeaderLimits limits) noexcept
    : allocator_(allocator), limits_(limits), fields_(allocator) {
}

HttpHeaders::HttpHeaders(HttpHeaders&& other) noexcept
    : allocator_(other.allocator_), limits_(other.limits_), fields_(Move(other.fields_)),
      totalBytes_(other.totalBytes_) {
    other.totalBytes_ = 0;
}

Result<void> HttpHeaders::TryAdd(StringView name, Span<const uint8> value) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (fields_.Size() >= limits_.maxFields || name.ByteCount() > limits_.maxNameBytes ||
        value.Size() > limits_.maxValueBytes || totalBytes_ > limits_.maxTotalBytes ||
        name.ByteCount() > limits_.maxTotalBytes - totalBytes_ ||
        value.Size() > limits_.maxTotalBytes - totalBytes_ - name.ByteCount()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (char c : name) {
        if (!detail::IsTokenByte(static_cast<uint8>(c))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (uint8 c : value) {
        if ((c < 0x20 && c != '\t') || c == 0x7f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    HttpHeader field(allocator_);
    auto result = field.name.TryAssign(name);
    if (result) {
        result = field.value.TryAppend(value);
    }

    if (result) {
        result = fields_.TryPushBack(Move(field));
    }

    if (result) {
        totalBytes_ += name.ByteCount() + value.Size();
    }

    return result;
}

usize HttpHeaders::Count() const noexcept {
    return fields_.Size();
}

usize HttpHeaders::TotalBytes() const noexcept {
    return totalBytes_;
}

const HttpHeader* HttpHeaders::At(usize index) const noexcept {
    return index < fields_.Size() ? &fields_[index] : nullptr;
}

const HttpHeader* HttpHeaders::FindFirst(StringView name) const noexcept {
    for (const HttpHeader& field : fields_) {
        if (EqualsIgnoringAsciiCase(field.name.View(), name)) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace rocks::http
