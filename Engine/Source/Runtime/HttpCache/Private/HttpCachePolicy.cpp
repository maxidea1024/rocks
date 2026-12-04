#include <HttpCache/HttpCachePolicy.h>

#include <Base/Checked.h>
#include <Core/Optional.h>
#include <Core/Text/NumberText.h>
#include <Core/Time/DateTime.h>

namespace rocks::http {

namespace {

constexpr uint64 MillisecondsPerSecond = 1000;
constexpr usize MaxHeadersBytes = 256 * 1024;

// 단일 응답 헤더를 넘나드는 임시 view이며 파싱 중에는 할당하지 않는다.
struct FreshnessFields {
    StringView block;
    StringView contentType;
    StringView contentEncoding;
    StringView contentLanguage;
    StringView etag;
    StringView lastModified;
    bool noCache = false;
    bool hasControl = false;
    bool hasVary = false;
    Optional<uint64> maxAge;
    Optional<uint64> sharedMaxAge;
    Optional<uint64> age;
    Optional<uint64> date;
    Optional<uint64> expires;
};

bool IsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

// 필드 이름의 token, 제어 문자 및 이전 줄 연장의 모호성을 먼저 검사한다.
bool IsFieldName(StringView name) noexcept {
    constexpr StringView punctuation("!#$%&'*+-.^`_|~");
    if (name.IsEmpty()) {
        return false;
    }

    for (char c : name) {
        if (!IsDigit(c) && !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
            !punctuation.Contains(StringView(&c, 1), StringComparison::CaseSensitive)) {
            return false;
        }
    }

    return true;
}

bool IsFieldValue(StringView value) noexcept {
    for (char c : value) {
        const uint8 byte = static_cast<uint8>(c);
        if ((byte < 0x20 && c != '\t') || byte == 0x7f) {
            return false;
        }
    }

    return true;
}

bool ReadDeltaMs(StringView text, Optional<uint64>& field) noexcept {
    if (field || text.IsEmpty() || !IsDigit(*text.Data())) {
        return false;
    }

    auto seconds = TryParseUInt64(text);
    uint64 ms = 0;
    if (!seconds || !TryMultiply(seconds.Value(), MillisecondsPerSecond, ms)) {
        return false;
    }

    field.Emplace(ms);
    return true;
}

// 새로 보내는 HTTP 날짜의 IMF-fixdate 형식만 저장 판단에 사용한다. 구형 형식이나 달력에
// 존재하지 않는 날짜는 재사용하지 않는다. UTC 변환과 요일 계산은 엔진 달력에 맡긴다.
bool ReadDateMs(StringView text, Optional<uint64>& field) noexcept {
    if (field || text.ByteCount() != 29 || text.SliceBytes(3, 2) != ", " || text.Data()[7] != ' ' ||
        text.Data()[11] != ' ' || text.Data()[16] != ' ' || text.Data()[19] != ':' ||
        text.Data()[22] != ':' || text.SliceBytes(25, 4) != " GMT") {
        return false;
    }

    const char* data = text.Data();
    constexpr usize digits[] = {5, 6, 12, 13, 14, 15, 17, 18, 20, 21, 23, 24};
    for (usize index : digits) {
        if (!IsDigit(data[index])) {
            return false;
        }
    }

    constexpr StringView months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    constexpr StringView days[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    const auto pair = [data](usize pos) noexcept {
        return (data[pos] - '0') * 10 + data[pos + 1] - '0';
    };
    const auto month = text.SliceBytes(8, 3);
    int32 monthIndex = 0;
    for (StringView candidate : months) {
        ++monthIndex;
        if (month != candidate) {
            continue;
        }

        auto utc = DateTime::TryFromDate(pair(12) * 100 + pair(14), monthIndex, pair(5), pair(17),
                                         pair(20), pair(23));
        if (!utc || days[static_cast<usize>(utc.Value().GetDayOfWeek())] != text.SliceBytes(0, 3)) {
            return false;
        }

        const int64 seconds = utc.Value().ToUnixSeconds();
        if (seconds < 0) {
            return false;
        }

        field.Emplace(static_cast<uint64>(seconds) * MillisecondsPerSecond);
        return true;
    }

    return false;
}

// 이해하는 지시자만 재사용한다. private/no-cache의 따옴표 인자, 미지원 확장 및
// 중복 max-age는 모두 거부하므로 따옴표 안의 쉼표를 다른 지시자로 오인하지 않는다.
bool ReadCacheControl(StringView value, FreshnessFields& fields) noexcept {
    fields.hasControl = true;
    for (;;) {
        StringView directive = value;
        const bool more = value.Split(",", directive, value);
        directive = directive.TrimAscii();

        StringView name, argument;
        if (directive.Split("=", name, argument)) {
            if (EqualsIgnoringAsciiCase(name, "max-age")) {
                if (!ReadDeltaMs(argument, fields.maxAge)) {
                    return false;
                }
            } else if (EqualsIgnoringAsciiCase(name, "s-maxage")) {
                if (!ReadDeltaMs(argument, fields.sharedMaxAge)) {
                    return false;
                }
            } else {
                return false;
            }
        } else if (EqualsIgnoringAsciiCase(directive, "no-cache")) {
            fields.noCache = true;
        } else if (!EqualsIgnoringAsciiCase(directive, "public") &&
                   !EqualsIgnoringAsciiCase(directive, "immutable") &&
                   !EqualsIgnoringAsciiCase(directive, "must-revalidate") &&
                   !EqualsIgnoringAsciiCase(directive, "proxy-revalidate") &&
                   !EqualsIgnoringAsciiCase(directive, "no-transform")) {
            return false;
        }

        if (!more) {
            return true;
        }
    }
}

// RFC 9110 §8.8.3. 따옴표 안의 태그는 escape된 문자열이 아니라 불투명한 바이트다.
// 길이 0의 opaque-tag(따옴표 두 개)도 유효하며, 외부 공백만 이미 제거되어 있다.
bool IsEntityTag(StringView value) noexcept {
    constexpr usize MaxEntityTagBytes = 1024;
    if (value.ByteCount() > MaxEntityTagBytes) {
        return false;
    }

    if (value.StartsWith("W/", StringComparison::CaseSensitive)) {
        value = value.SliceBytes(2, value.ByteCount() - 2);
    }

    if (value.ByteCount() < 2 || value.Data()[0] != '"' ||
        value.Data()[value.ByteCount() - 1] != '"') {
        return false;
    }

    for (usize i = 1; i + 1 < value.ByteCount(); ++i) {
        const auto byte = static_cast<uint8>(value.Data()[i]);
        if (byte < 0x21 || byte == 0x22 || byte == 0x7f) {
            return false;
        }
    }

    return true;
}

bool ReadRepresentationField(StringView value, StringView& field) noexcept {
    constexpr usize MaxRepresentationFieldBytes = 1024;
    if (value.IsEmpty() || !field.IsEmpty() || value.ByteCount() > MaxRepresentationFieldBytes) {
        return false;
    }

    field = value;
    return true;
}

// 저장 키는 이 두 요청 헤더의 존재 여부와 정확한 바이트를 항상 포함한다.
bool ReadVary(StringView value) noexcept {
    for (;;) {
        StringView name = value;
        const bool more = value.Split(",", name, value);
        name = name.TrimAscii();
        if (!EqualsIgnoringAsciiCase(name, "Accept") &&
            !EqualsIgnoringAsciiCase(name, "Accept-Language")) {
            return false;
        }

        if (!more) {
            return true;
        }
    }
}

bool ReadField(StringView name, StringView value, FreshnessFields& fields) noexcept {
    if (EqualsIgnoringAsciiCase(name, "Vary")) {
        fields.hasVary = true;
        return ReadVary(value);
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Type")) {
        return ReadRepresentationField(value, fields.contentType);
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Encoding")) {
        return ReadRepresentationField(value, fields.contentEncoding);
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Language")) {
        return ReadRepresentationField(value, fields.contentLanguage);
    }

    if (EqualsIgnoringAsciiCase(name, "ETag")) {
        if (!fields.etag.IsEmpty() || !IsEntityTag(value)) {
            return false;
        }

        fields.etag = value;
        return true;
    }

    if (EqualsIgnoringAsciiCase(name, "Last-Modified")) {
        Optional<uint64> millis;
        if (!fields.lastModified.IsEmpty() || !ReadDateMs(value, millis)) {
            return false;
        }

        fields.lastModified = value;
        return true;
    }

    // hop-by-hop 필드로 지정된 ETag나 캐시 정책은 디스크에 남기지 않는다.
    if (EqualsIgnoringAsciiCase(name, "Connection")) {
        return EqualsIgnoringAsciiCase(value, "close") ||
               EqualsIgnoringAsciiCase(value, "keep-alive");
    }

    if (EqualsIgnoringAsciiCase(name, "Cache-Control")) {
        return ReadCacheControl(value, fields);
    }

    if (EqualsIgnoringAsciiCase(name, "Age")) {
        return ReadDeltaMs(value, fields.age);
    }

    if (EqualsIgnoringAsciiCase(name, "Date")) {
        return ReadDateMs(value, fields.date);
    }

    if (EqualsIgnoringAsciiCase(name, "Expires")) {
        return ReadDateMs(value, fields.expires);
    }

    // 현재 키는 URL만 포함한다. 표현 변형, 부분 응답, 쿠키 및 trailer를 보관하지 않는다.
    return !EqualsIgnoringAsciiCase(name, "Set-Cookie") &&
           !EqualsIgnoringAsciiCase(name, "Content-Range") &&
           !EqualsIgnoringAsciiCase(name, "Pragma") && !EqualsIgnoringAsciiCase(name, "Trailer") &&
           !EqualsIgnoringAsciiCase(name, "Set-Cookie2") &&
           !EqualsIgnoringAsciiCase(name, "Authentication-Info") &&
           !EqualsIgnoringAsciiCase(name, "WWW-Authenticate") &&
           !EqualsIgnoringAsciiCase(name, "Proxy-Authenticate");
}

int StatusCode(StringView line) noexcept {
    StringView version, status;
    if (!line.Split(" ", version, status) ||
        (version != "HTTP/1.0" && version != "HTTP/1.1" && version != "HTTP/2" &&
         version != "HTTP/3") ||
        status.ByteCount() < 3 || (status.ByteCount() > 3 && status.Data()[3] != ' ') ||
        !IsFieldValue(status)) {
        return 0;
    }

    const char* code = status.Data();
    if (!IsDigit(code[0]) || !IsDigit(code[1]) || !IsDigit(code[2])) {
        return 0;
    }

    return (code[0] - '0') * 100 + (code[1] - '0') * 10 + code[2] - '0';
}

bool ReadFinalResponse(Span<const uint8> bytes, int expected, FreshnessFields& fields) noexcept {
    if (bytes.IsEmpty() || bytes.Size() > MaxHeadersBytes) {
        return false;
    }

    StringView raw(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    StringView line;
    while (raw.Split("\r\n", line, raw)) {
        const int code = StatusCode(line);
        const bool informational = code >= 100 && code < 200 && code != 101;
        if (!informational && code != expected) {
            return false;
        }

        const StringView block = raw;
        for (;;) {
            if (!raw.Split("\r\n", line, raw)) {
                return false;
            }

            if (line.IsEmpty()) {
                break;
            }

            StringView name, value;
            if (!line.Split(":", name, value) || !IsFieldName(name) || !IsFieldValue(value) ||
                (!informational && !ReadField(name, value.TrimAscii(), fields))) {
                return false;
            }
        }

        if (!informational) {
            fields.block = block;
            return raw.IsEmpty();
        }
    }

    return false;
}

uint64 FreshLifetimeMs(const FreshnessFields& fields, uint64 receivedUtcMs,
                       uint64 requestElapsedMs) noexcept {
    if (fields.noCache) {
        return 0;
    }

    const uint64 date = fields.date.ValueOr(receivedUtcMs);
    const uint64 expires = fields.expires.ValueOr(date);
    uint64 lifetime = fields.maxAge.ValueOr(expires > date ? expires - date : 0);
    if (fields.sharedMaxAge && *fields.sharedMaxAge < lifetime) {
        lifetime = *fields.sharedMaxAge;
    }

    // RFC 9111 §4.2.3. Age에는 전송 경과 시간을 더하고, Date에서 구한 겉보기 나이와 비교한다.
    uint64 age = 0;
    if (!TryAdd(fields.age.ValueOr(0), requestElapsedMs, age)) {
        return 0;
    }

    const uint64 apparentAge = receivedUtcMs > date ? receivedUtcMs - date : 0;
    if (apparentAge > age) {
        age = apparentAge;
    }

    return lifetime > age ? lifetime - age : 0;
}

bool HasStorageReason(const FreshnessFields& fields) noexcept {
    return fields.maxAge || fields.expires || !fields.etag.IsEmpty() ||
           !fields.lastModified.IsEmpty();
}

// 304에 강한 ETag가 오면 저장본도 동일한 강한 태그여야 한다. 약한 응답 태그는 opaque
// 부분을 비교한다. Last-Modified 단독 조건 요청은 동일한 수정 시각으로 확인한다.
bool MatchesValidator(const FreshnessFields& stored, const FreshnessFields& update) noexcept {
    if (!stored.etag.IsEmpty()) {
        if (update.etag.IsEmpty()) {
            return false;
        }

        if (!update.etag.StartsWith("W/", StringComparison::CaseSensitive)) {
            return update.etag == stored.etag;
        }

        const StringView opaque = update.etag.SliceBytes(2, update.etag.ByteCount() - 2);
        const StringView old = stored.etag;
        return opaque == (old.StartsWith("W/", StringComparison::CaseSensitive)
                              ? old.SliceBytes(2, old.ByteCount() - 2)
                              : old);
    }

    // 서버가 새 ETag를 제시하면 해당 태그와 저장본의 동일성을 확정할 수 없다.
    return update.etag.IsEmpty() && !stored.lastModified.IsEmpty() &&
           stored.lastModified == update.lastModified;
}

// 304에서 받은 같은 이름의 필드는 이전 응답의 해당 필드 전체를 대체한다.
// Age와 Date는 새 검증 응답을 기준으로 재산정한다. 둘 다 없으면 수신 시각과 Age 0을 쓴다.
bool KeepStoredField(StringView name, const FreshnessFields* update) noexcept {
    if (EqualsIgnoringAsciiCase(name, "Vary")) {
        return !update || !update->hasVary;
    }

    if (EqualsIgnoringAsciiCase(name, "Cache-Control")) {
        return !update || !update->hasControl;
    }

    if (EqualsIgnoringAsciiCase(name, "Age") || EqualsIgnoringAsciiCase(name, "Date")) {
        return !update;
    }

    if (EqualsIgnoringAsciiCase(name, "Expires")) {
        return !update || !update->expires;
    }

    if (EqualsIgnoringAsciiCase(name, "ETag")) {
        return !update || update->etag.IsEmpty();
    }

    if (EqualsIgnoringAsciiCase(name, "Last-Modified")) {
        return !update || update->lastModified.IsEmpty();
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Type")) {
        return !update || update->contentType.IsEmpty();
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Language")) {
        return !update || update->contentLanguage.IsEmpty();
    }

    if (EqualsIgnoringAsciiCase(name, "Content-Encoding")) {
        return !update || update->contentEncoding.IsEmpty();
    }

    return false;
}

Result<void> AppendText(Array<uint8>& output, StringView text) noexcept {
    if (text.ByteCount() > MaxHeadersBytes - output.Size()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return output.TryAppend({reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()});
}

Result<void> AppendStoredFields(Array<uint8>& output, StringView block,
                                const FreshnessFields* update) noexcept {
    StringView line;
    while (block.Split("\r\n", line, block) && !line.IsEmpty()) {
        StringView name, value;
        if (line.Split(":", name, value) && KeepStoredField(name, update)) {
            auto field = AppendText(output, line);
            if (!field) {
                return field;
            }

            if (auto end = AppendText(output, "\r\n"); !end) {
                return end;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StoreFields(const FreshnessFields& stored, const FreshnessFields* update,
                         Array<uint8>& out) noexcept {
    Array<uint8> next(out.GetAllocator());
    auto result = AppendText(next, "HTTP/1.1 200 OK\r\n");
    if (result) {
        result = AppendStoredFields(next, stored.block, update);
    }

    if (result && update) {
        result = AppendStoredFields(next, update->block, nullptr);
    }

    if (result) {
        result = AppendText(next, "\r\n");
    }

    if (result) {
        out = Move(next);
    }

    return result;
}

} // namespace

HttpCachePolicy InspectCacheResponse(Span<const uint8> headers200, uint64 receivedUtcMs,
                                     uint64 requestElapsedMs) noexcept {
    FreshnessFields fields;
    if (!ReadFinalResponse(headers200, 200, fields) || !HasStorageReason(fields)) {
        return {};
    }

    return {true, FreshLifetimeMs(fields, receivedUtcMs, requestElapsedMs), fields.etag,
            fields.lastModified};
}

Result<void> MakeStoredCacheHeaders(Span<const uint8> headers200, Array<uint8>& out) noexcept {
    FreshnessFields fields;
    if (!ReadFinalResponse(headers200, 200, fields) || !HasStorageReason(fields)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return StoreFields(fields, nullptr, out);
}

Result<void> MergeValidatedCacheHeaders(Span<const uint8> stored200, Span<const uint8> received304,
                                        Array<uint8>& out) noexcept {
    FreshnessFields stored, update;
    if (!ReadFinalResponse(stored200, 200, stored) ||
        !ReadFinalResponse(received304, 304, update) || !MatchesValidator(stored, update) ||
        (!update.contentEncoding.IsEmpty() &&
         !EqualsIgnoringAsciiCase(stored.contentEncoding, update.contentEncoding))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return StoreFields(stored, &update, out);
}

} // namespace rocks::http
