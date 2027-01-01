#include "NetReportWriting.h"

#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr double PercentScale = 100.0;
constexpr double ReportNanosecondsToSeconds = 1e-9;

} // namespace

ReportText::ReportText() noexcept : text_(NetAllocator()) {
}

double PercentOf(uint64 part, uint64 whole) noexcept {
    return whole == 0 ? 0.0 : PercentScale * static_cast<double>(part) / static_cast<double>(whole);
}

double RelativeSeconds(uint64 timeNs, uint64 originNs) noexcept {
    return timeNs > originNs ? static_cast<double>(timeNs - originNs) * ReportNanosecondsToSeconds
                             : 0.0;
}

const char* DirectionName(NetCaptureDirection direction) noexcept {
    return direction == NetCaptureDirection::Sent ? "sent" : "received";
}

void Field(JsonWriter& json, StringView key, uint64 value) noexcept {
    (void)json.Key(key);
    (void)json.UInt64(value);
}

void Field(JsonWriter& json, StringView key, double value) noexcept {
    (void)json.Key(key);
    (void)json.Double(value);
}

void Field(JsonWriter& json, StringView key, StringView value) noexcept {
    (void)json.Key(key);
    (void)json.String(value);
}

void BoolField(JsonWriter& json, StringView key, bool value) noexcept {
    (void)json.Key(key);
    (void)json.Bool(value);
}

} // namespace rocks::net

namespace rocks {

Result<void> Formatter<net::PrintableText>::Format(StringBuilderBase& out,
                                                   const net::PrintableText& value,
                                                   StringView spec) noexcept {
    if (!spec.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView text = value.text;
    if (!text.IsValidUtf8()) {
        return out.TryAppend("(invalid text)");
    }

    // 바꾸는 문자는 모두 ASCII라 그 앞뒤에서 잘라도 UTF-8이 깨지지 않는다.
    usize begin = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const uint8 byte = static_cast<uint8>(text.Data()[index]);
        const bool isControl = byte < 0x20 || byte == 0x7F;
        if (!isControl && byte != '"') {
            continue;
        }

        if (auto written = out.TryAppend(text.SliceBytes(begin, index - begin)); !written) {
            return written;
        }

        if (auto written = out.TryAppendAscii(isControl ? ' ' : '\''); !written) {
            return written;
        }

        begin = index + 1;
    }

    return out.TryAppend(text.SliceBytes(begin, text.ByteCount() - begin));
}

Result<void> Formatter<net::OptionalNumber>::Format(StringBuilderBase& out,
                                                    const net::OptionalNumber& value,
                                                    StringView spec) noexcept {
    if (!spec.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return value.has ? out.TryAppendFormat("{:.1f}", value.value) : out.TryAppend("-");
}

} // namespace rocks
