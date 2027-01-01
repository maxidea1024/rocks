#include "NetReportWriting.h"

#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr double PercentScale = 100.0;
constexpr double ReportNanosecondsToSeconds = 1e-9;

} // namespace

void AppendPrintable(StringBuilderBase& out, StringView text) noexcept {
    if (!text.IsValidUtf8()) {
        (void)out.TryAppend("(invalid text)");
        return;
    }

    // 바꾸는 문자는 모두 ASCII라 그 앞뒤에서 잘라도 UTF-8이 깨지지 않는다.
    usize begin = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const uint8 value = static_cast<uint8>(text.Data()[index]);
        const bool isControl = value < 0x20 || value == 0x7F;
        if (isControl || value == '"') {
            (void)out.TryAppend(text.SliceBytes(begin, index - begin));
            (void)out.TryAppendAscii(isControl ? ' ' : '\'');
            begin = index + 1;
        }
    }

    (void)out.TryAppend(text.SliceBytes(begin, text.ByteCount() - begin));
}

String Printable(StringView text) noexcept {
    StringBuilder<> safe(NetAllocator());
    AppendPrintable(safe, text);
    String result(NetAllocator());
    (void)result.TryAssign(safe.View());
    return result;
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
