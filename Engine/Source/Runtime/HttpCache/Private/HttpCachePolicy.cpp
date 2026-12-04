#include <HttpCache/HttpCachePolicy.h>

#include <Base/Checked.h>
#include <Core/Optional.h>
#include <Core/Text/NumberText.h>
#include <Core/Time/DateTime.h>
#include <HttpRequest/HttpSyntax.h>

namespace rocks::http {

namespace {

constexpr uint64 MillisecondsPerSecond = 1000;
// IMF-fixdate("Sun, 06 Nov 1994 08:49:37 GMT")의 길이와 각 칸의 위치다(RFC 9110 5.6.7).
constexpr usize ImfFixdateBytes = 29;
constexpr usize ImfDayNameBytes = 3;
constexpr usize ImfDayOffset = 5;
constexpr usize ImfMonthOffset = 8;
constexpr usize ImfYearOffset = 12;
constexpr usize ImfHourOffset = 17;
constexpr usize ImfMinuteOffset = 20;
constexpr usize ImfSecondOffset = 23;
constexpr usize ImfZoneOffset = 25;
constexpr uint32 YearsPerCentury = 100;
// 상태 줄의 상태 코드 자릿수다("HTTP/1.1 200 OK").
constexpr usize StatusCodeDigits = 3;
constexpr int32 FirstInformationalStatus = 100;
constexpr int32 FirstSuccessStatus = 200;
constexpr int32 SwitchingProtocolsStatus = 101;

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
    // Cache-Control이 없을 때만 보는 HTTP/1.0 Pragma: no-cache다(RFC 9111 5.4). 저장 헤더에도
    // 남긴다 — 304 병합 뒤에도 재검증이 유지되게.
    bool pragmaNoCache = false;
    bool hasPragma = false;
    Optional<uint64> maxAge;
    Optional<uint64> age;
    Optional<uint64> date;
    // 무효한 Expires("0" 등)는 과거 시각(0)으로 둔다(RFC 9111 5.3).
    Optional<uint64> expires;
};

bool IsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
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
    if (field || text.ByteCount() != ImfFixdateBytes ||
        text.SliceBytes(ImfDayNameBytes, 2) != ", " || text.Data()[ImfMonthOffset - 1] != ' ' ||
        text.Data()[ImfYearOffset - 1] != ' ' || text.Data()[ImfHourOffset - 1] != ' ' ||
        text.Data()[ImfMinuteOffset - 1] != ':' || text.Data()[ImfSecondOffset - 1] != ':' ||
        text.SliceBytes(ImfZoneOffset, ImfFixdateBytes - ImfZoneOffset) != " GMT") {
        return false;
    }

    const char* data = text.Data();
    constexpr usize digits[] = {ImfDayOffset,        ImfDayOffset + 1,  ImfYearOffset,
                                ImfYearOffset + 1,   ImfYearOffset + 2, ImfYearOffset + 3,
                                ImfHourOffset,       ImfHourOffset + 1, ImfMinuteOffset,
                                ImfMinuteOffset + 1, ImfSecondOffset,   ImfSecondOffset + 1};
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
    const auto month = text.SliceBytes(ImfMonthOffset, ImfDayNameBytes);
    int32 monthIndex = 0;
    for (StringView candidate : months) {
        ++monthIndex;
        if (month != candidate) {
            continue;
        }

        auto utc = DateTime::TryFromDate(
            pair(ImfYearOffset) * YearsPerCentury + pair(ImfYearOffset + 2), monthIndex,
            pair(ImfDayOffset), pair(ImfHourOffset), pair(ImfMinuteOffset), pair(ImfSecondOffset));
        if (!utc || days[static_cast<usize>(utc.Value().GetDayOfWeek())] !=
                        text.SliceBytes(0, ImfDayNameBytes)) {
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
                // 공유 캐시 전용이다(RFC 9111 5.2.2.10) — 이 비공유 캐시는 형식만 보고 무시한다.
                Optional<uint64> ignored;
                if (!ReadDeltaMs(argument, ignored)) {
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
        // 무효하거나 겹친 Expires는 이미 만료된 것으로 본다(저장을 막지 않는다 — max-age가 있으면
        // 그것이 우선한다. RFC 9111 5.3).
        if (!ReadDateMs(value, fields.expires)) {
            fields.expires.Reset();
            fields.expires.Emplace(0);
        }

        return true;
    }

    if (EqualsIgnoringAsciiCase(name, "Pragma")) {
        fields.hasPragma = true;
        fields.pragmaNoCache |= value.Contains("no-cache", StringComparison::IgnoreAsciiCase);
        return true;
    }

    // 현재 키는 URL만 포함한다. 표현 변형, 부분 응답, 쿠키 및 trailer를 보관하지 않는다.
    return !EqualsIgnoringAsciiCase(name, "Set-Cookie") &&
           !EqualsIgnoringAsciiCase(name, "Content-Range") &&
           !EqualsIgnoringAsciiCase(name, "Trailer") &&
           !EqualsIgnoringAsciiCase(name, "Set-Cookie2") &&
           !EqualsIgnoringAsciiCase(name, "Authentication-Info") &&
           !EqualsIgnoringAsciiCase(name, "WWW-Authenticate") &&
           !EqualsIgnoringAsciiCase(name, "Proxy-Authenticate");
}

int32 StatusCode(StringView line) noexcept {
    StringView version, status;
    if (!line.Split(" ", version, status) ||
        (version != "HTTP/1.0" && version != "HTTP/1.1" && version != "HTTP/2" &&
         version != "HTTP/3") ||
        status.ByteCount() < StatusCodeDigits ||
        (status.ByteCount() > StatusCodeDigits && status.Data()[StatusCodeDigits] != ' ') ||
        !IsFieldValue(status)) {
        return 0;
    }

    const char* code = status.Data();
    if (!IsDigit(code[0]) || !IsDigit(code[1]) || !IsDigit(code[2])) {
        return 0;
    }

    return (code[0] - '0') * 100 + (code[1] - '0') * 10 + code[2] - '0';
}

// 입력 크기는 받은 클라이언트의 응답 헤더 한도(HttpClientOptions)가 이미 묶는다 — 여기서 따로
// 자르지 않는다(한도가 둘이면 큰 응답을 받고도 조용히 저장하지 못한다).
bool ReadFinalResponse(Span<const uint8> bytes, int32 expected, FreshnessFields& fields) noexcept {
    if (bytes.IsEmpty()) {
        return false;
    }

    StringView raw(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    StringView line;
    while (raw.Split("\r\n", line, raw)) {
        const int32 code = StatusCode(line);
        const bool informational = code >= FirstInformationalStatus && code < FirstSuccessStatus &&
                                   code != SwitchingProtocolsStatus;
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
            if (!line.Split(":", name, value) || !IsToken(name) || !IsFieldValue(value) ||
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
    if (fields.noCache || (!fields.hasControl && fields.pragmaNoCache)) {
        return 0;
    }

    const uint64 date = fields.date.ValueOr(receivedUtcMs);
    const uint64 expires = fields.expires.ValueOr(date);
    const uint64 lifetime = fields.maxAge.ValueOr(expires > date ? expires - date : 0);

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
// 부분을 비교한다. 304가 Last-Modified를 보내면 같은 수정 시각이어야 한다. 304가 validator를
// 하나도 보내지 않으면(RFC 9110 15.4.5는 요구하지 않는다) 이 저장본 하나에 보낸 조건부 요청의
// 답이므로 받아들인다(RFC 9111 4.3.4 — 단일 저장본).
bool MatchesValidator(const FreshnessFields& stored, const FreshnessFields& update) noexcept {
    if (update.etag.IsEmpty() && update.lastModified.IsEmpty()) {
        return true;
    }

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

    if (EqualsIgnoringAsciiCase(name, "Pragma")) {
        return !update || !update->hasPragma;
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
    if (!ReadFinalResponse(headers200, HttpStatusOk, fields) || !HasStorageReason(fields)) {
        return {};
    }

    return {true, FreshLifetimeMs(fields, receivedUtcMs, requestElapsedMs), fields.etag,
            fields.lastModified};
}

Result<void> MakeStoredCacheHeaders(Span<const uint8> headers200, Array<uint8>& out) noexcept {
    FreshnessFields fields;
    if (!ReadFinalResponse(headers200, HttpStatusOk, fields) || !HasStorageReason(fields)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return StoreFields(fields, nullptr, out);
}

Result<void> MergeValidatedCacheHeaders(Span<const uint8> stored200, Span<const uint8> received304,
                                        Array<uint8>& out) noexcept {
    FreshnessFields stored, update;
    if (!ReadFinalResponse(stored200, HttpStatusOk, stored) ||
        !ReadFinalResponse(received304, HttpStatusNotModified, update) ||
        !MatchesValidator(stored, update) ||
        (!update.contentEncoding.IsEmpty() &&
         !EqualsIgnoringAsciiCase(stored.contentEncoding, update.contentEncoding))) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return StoreFields(stored, &update, out);
}

} // namespace rocks::http
