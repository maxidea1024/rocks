#include <TextureTools/IesProfile.h>

#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NumberText.h>

// IES profile 해석과 표본이다(Docs/Design/Renderer 32.14.6절 — UE 5.8 IESLoader.cpp 줄 단위 규칙).
// 각·표본 연산은 UE처럼 float다.
namespace rocks {
namespace {

// UE FMath::Fmod가 0으로 보는 나눔 수 상한이다(UE SMALL_NUMBER).
constexpr float IesFmodMinDivisor = 1.0e-8f;
// ComputeFilterPos가 분수를 0으로 두는 각 간격이다(UE 0.0001f).
constexpr float IesFilterMinDelta = 0.0001f;
// 수평각 전체(도)와 수직각 전체(도)다(UE ExtractInRGBA16F).
constexpr float IesHorizontalRange = 360.0f;
constexpr float IesVerticalRange = 180.0f;
constexpr uint8 IesCarriageReturn = 13;
constexpr uint8 IesLineFeed = 10;
constexpr uint8 IesSpace = ' ';
constexpr int64 IesDecimalBase = 10;
// TILT 줄 접두와 머리의 버리는 실수 칸 수(너비·길이·높이·ballast·future·입력 watts)다.
constexpr StringView IesTiltPrefix = "TILT=";
constexpr int32 IesIgnoredHeaderFloats = 6;

// 0 종료를 흉내 내는 읽기 위치다(끝이면 0을 읽는다).
struct IesCursor {
    Span<const uint8> bytes;
    usize at = 0;

    uint8 Peek(usize offset = 0) const noexcept {
        return at + offset < bytes.Size() ? bytes[at + offset] : 0;
    }

    bool AtEnd() const noexcept {
        return Peek() == 0;
    }
};

// UE JumpOverWhiteSpace다(CR LF와 공백 이하 byte를 건너뛴다).
void IesSkipWhiteSpace(IesCursor& cursor) noexcept {
    while (!cursor.AtEnd()) {
        if (cursor.Peek() == IesCarriageReturn && cursor.Peek(1) == IesLineFeed) {
            cursor.at += 2;
            continue;
        }

        if (cursor.Peek() <= IesSpace) {
            ++cursor.at;
            continue;
        }

        break;
    }
}

// UE GetLineContent다: 공백을 건너뛴 뒤 줄 끝(또는 stopOnWhiteSpace면 공백)까지 최대 255 byte를
// 읽는다. 종료 byte는 소비한다.
StringView IesReadLine(IesCursor& cursor, bool stopOnWhiteSpace) noexcept {
    IesSkipWhiteSpace(cursor);
    const usize start = cursor.at;
    usize length = 0;
    for (usize index = 0; index < IesProfileMaxLineBytes; ++index) {
        const uint8 value = cursor.Peek();
        if (value == 0) {
            break;
        }

        if (value == IesCarriageReturn && cursor.Peek(1) == IesLineFeed) {
            cursor.at += 2;
            break;
        }

        if (value == IesLineFeed) {
            ++cursor.at;
            break;
        }

        if (stopOnWhiteSpace && value <= IesSpace) {
            ++cursor.at;
            break;
        }

        ++cursor.at;
        ++length;
    }

    return StringView(reinterpret_cast<const char*>(cursor.bytes.Data()) + start, length);
}

bool IesIsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// C atof처럼 앞 공백 없는 토큰의 가장 긴 10진 실수 앞부분을 읽는다(없으면 0). 범위를 넘는 값은
// ±float 최대 유한값이다(C는 ±HUGE_VAL — 측정 파일에 없는 값이라 무한 대신 유한값으로 둔다).
float IesTokenToFloat(StringView token) noexcept {
    const char* text = token.Data();
    const usize size = token.ByteCount();
    // 정규화한 사본(정수부 — 없으면 "0", 소수부가 있으면 '.' + 소수부, 지수)을 TryParseDouble에
    // 넘긴다. 토큰은 IesProfileMaxLineBytes 이하라 사본도 그 안이다(정수부 "0" 하나를 더해도).
    char normalized[IesProfileMaxLineBytes + 2];
    usize length = 0;
    usize at = 0;
    bool negative = false;
    if (at < size && (text[at] == '+' || text[at] == '-')) {
        negative = text[at] == '-';
        ++at;
    }

    usize integerDigits = 0;
    while (at < size && IesIsDigit(text[at])) {
        normalized[length++] = text[at++];
        ++integerDigits;
    }

    usize fractionDigits = 0;
    if (at < size && text[at] == '.') {
        ++at;
        const usize dot = length;
        if (integerDigits == 0) {
            normalized[length++] = '0';
        }

        normalized[length++] = '.';
        while (at < size && IesIsDigit(text[at])) {
            normalized[length++] = text[at++];
            ++fractionDigits;
        }

        if (fractionDigits == 0) {
            length = integerDigits == 0 ? dot : length - 1;
        }
    }

    if (integerDigits + fractionDigits == 0) {
        return 0.0f;
    }

    if (at < size && (text[at] == 'e' || text[at] == 'E')) {
        usize exponent = at + 1;
        if (exponent < size && (text[exponent] == '+' || text[exponent] == '-')) {
            ++exponent;
        }

        if (exponent < size && IesIsDigit(text[exponent])) {
            normalized[length++] = 'e';
            if (text[at + 1] == '-') {
                normalized[length++] = '-';
            }

            while (exponent < size && IesIsDigit(text[exponent]) &&
                   length < IesProfileMaxLineBytes + 1) {
                normalized[length++] = text[exponent++];
            }
        }
    }

    const auto parsed = TryParseDouble(StringView(normalized, length));
    const double limit = static_cast<double>(NumericLimits<float>::Max());
    double value = parsed ? parsed.Value() : limit;
    value = value > limit ? limit : value;
    const float magnitude = static_cast<float>(value);
    return negative ? -magnitude : magnitude;
}

// C atoi처럼 앞 정수 부분을 읽는다(없으면 0, int32 범위 밖은 끝값).
int32 IesTokenToInt(StringView token) noexcept {
    const char* text = token.Data();
    const usize size = token.ByteCount();
    usize at = 0;
    bool negative = false;
    if (at < size && (text[at] == '+' || text[at] == '-')) {
        negative = text[at] == '-';
        ++at;
    }

    int64 value = 0;
    constexpr int64 Limit = int64{NumericLimits<int32>::Max()} + 1;
    while (at < size && IesIsDigit(text[at])) {
        value = value * IesDecimalBase + (text[at] - '0');
        if (value > Limit) {
            value = Limit;
        }

        ++at;
    }

    value = negative ? -value : value;
    if (value > NumericLimits<int32>::Max()) {
        return NumericLimits<int32>::Max();
    }

    return static_cast<int32>(value);
}

float IesReadFloat(IesCursor& cursor) noexcept {
    return IesTokenToFloat(IesReadLine(cursor, true));
}

int32 IesReadInt(IesCursor& cursor) noexcept {
    return IesTokenToInt(IesReadLine(cursor, true));
}

// UE FMath::Fmod다(나눔 수가 아주 작으면 0).
float IesFmod(float value, float divisor) noexcept {
    if (math::Abs(divisor) <= IesFmodMinDivisor) {
        return 0.0f;
    }

    return math::Fmod(value, divisor);
}

// UE ComputeFilterPos다(정렬된 목록에서의 분수 위치).
float IesFilterPosition(float value, const Array<float>& sorted) noexcept {
    uint32 start = 0;
    uint32 end = static_cast<uint32>(sorted.Size()) - 1;
    if (value < sorted[start]) {
        return 0.0f;
    }

    if (value > sorted[end]) {
        return static_cast<float>(end);
    }

    while (start < end) {
        const uint32 test = (start + end + 1) / 2;
        if (value >= sorted[test]) {
            start = test;
        } else {
            end = test - 1;
        }
    }

    float fraction = 0.0f;
    if (start + 1 < static_cast<uint32>(sorted.Size())) {
        const float delta = sorted[start + 1] - sorted[start];
        if (delta > IesFilterMinDelta) {
            fraction = (value - sorted[start]) / delta;
        }
    }

    return static_cast<float>(start) + fraction;
}

// UE FMath::Lerp(A, B, Alpha) = A + Alpha × (B − A)다.
float IesLerp(float a, float b, float alpha) noexcept {
    return a + alpha * (b - a);
}

} // namespace

float IesProfile::MaxCandela() const noexcept {
    float result = 0.0f;
    for (float value : candela) {
        result = value > result ? value : result;
    }

    return result;
}

float IesProfile::Sample(float horizontalDegrees, float verticalDegrees) const noexcept {
    if (horizontalAngles.IsEmpty() || verticalAngles.IsEmpty()) {
        return 0.0f;
    }

    float u = 0.0f;
    float v = 0.0f;
    if (type == IesPhotometricType::TypeA) {
        const float vertical = math::DegreesToRadians(verticalDegrees);
        const float horizontal = math::DegreesToRadians(horizontalDegrees);
        const float x = math::Cos(vertical);
        const float y = math::Sin(vertical) * math::Sin(horizontal);
        const float z = math::Sin(vertical) * math::Cos(horizontal);
        const float newVertical = math::RadiansToDegrees(math::Asin(z));
        const float newHorizontal = -math::RadiansToDegrees(math::Atan2(y, x));
        u = IesFilterPosition(newHorizontal, horizontalAngles);
        v = IesFilterPosition(newVertical, verticalAngles);
    } else {
        // 대칭(IES 형식 문서 — 마지막 수평각 0: 축 대칭, 90: 사분면, 180: 0–180 면, 360: 없음,
        // 첫 값 90·마지막 270: 90–270 면).
        float angle = horizontalDegrees;
        const float last = horizontalAngles[horizontalAngles.Size() - 1];
        const float first = horizontalAngles[0];
        if (last > 0.0f && angle > last) {
            // UE: (int32)HAngle / HAngles.Last() — 정수로 자른 각을 float로 나눈 몫을 다시 자른다.
            const int32 quadrant =
                static_cast<int32>(static_cast<float>(static_cast<int32>(angle)) / last);
            if (quadrant == 1 || quadrant == 3) {
                angle = last - IesFmod(angle, last);
            } else {
                angle = IesFmod(angle, last);
            }
        } else if (first > 0.0f && angle < first) {
            angle = last - first - angle;
        }

        u = IesFilterPosition(angle, horizontalAngles);
        v = IesFilterPosition(verticalDegrees, verticalAngles);
    }

    // UE InterpolateBilinear·InterpolatePoint(번호는 각 수로 나머지 — 끝 너머는 첫 칸).
    const uint32 horizontalCount = static_cast<uint32>(horizontalAngles.Size());
    const uint32 verticalCount = static_cast<uint32>(verticalAngles.Size());
    const auto point = [&](uint32 x, uint32 y) noexcept {
        return candela[usize{y % verticalCount} + usize{verticalCount} * (x % horizontalCount)];
    };
    const uint32 x = static_cast<uint32>(static_cast<int32>(u));
    const uint32 y = static_cast<uint32>(static_cast<int32>(v));
    const float fractionX = u - static_cast<float>(x);
    const float fractionY = v - static_cast<float>(y);
    const float p00 = point(x, y);
    const float p10 = point(x + 1, y);
    const float p01 = point(x, y + 1);
    const float p11 = point(x + 1, y + 1);
    const float p0 = IesLerp(p00, p01, fractionY);
    const float p1 = IesLerp(p10, p11, fractionY);
    return IesLerp(p0, p1, fractionX);
}

Result<void> ParseIesProfile(Span<const uint8> bytes, IesProfile& out,
                             StringView& reason) noexcept {
    const auto fail = [&reason](StringView message) noexcept {
        reason = message;
        return Result<void>::Failure(ErrorCode::CorruptData);
    };

    out.type = IesPhotometricType::TypeC;
    out.verticalAngles.Clear();
    out.horizontalAngles.Clear();
    out.candela.Clear();
    out.brightness = 0.0f;
    reason = {};

    IesCursor cursor{bytes, 0};
    // 판 줄(1986은 판 줄이 없어 처음으로 되돌린다). 판은 해석 규칙을 바꾸지 않는다(UE와 같다).
    {
        const StringView first = IesReadLine(cursor, false);
        if (!EqualsIgnoringAsciiCase(first, "IESNA:LM-63-1995") &&
            !EqualsIgnoringAsciiCase(first, "IESNA91") &&
            !EqualsIgnoringAsciiCase(first, "IESNA:LM-63-2002")) {
            cursor.at = 0;
        }
    }

    while (!cursor.AtEnd()) {
        const StringView line = IesReadLine(cursor, false);
        if (line == "TILT=NONE") {
            break;
        }

        if (line.ByteCount() >= IesTiltPrefix.ByteCount() &&
            line.SliceBytes(0, IesTiltPrefix.ByteCount()) == IesTiltPrefix) {
            return fail("HeaderError");
        }
    }

    const int32 lightCount = IesReadInt(cursor);
    if (lightCount < 1) {
        return fail("Light count needs to be positive.");
    }

    (void)IesReadFloat(cursor); // lumens per lamp
    const float candelaMultiplier = IesReadFloat(cursor);
    if (candelaMultiplier < 0.0f) {
        return fail("CandelaMult is negative");
    }

    const int32 verticalCount = IesReadInt(cursor);
    const int32 horizontalCount = IesReadInt(cursor);
    // UE는 0을 받은 뒤 표본에서 check로 멈춘다 — Rocks는 해석에서 거부한다.
    if (verticalCount < 1) {
        return fail("VAnglesNum is not valid");
    }

    if (horizontalCount < 1) {
        return fail("HAnglesNum is not valid");
    }

    const int32 photometric = IesReadInt(cursor);
    if (photometric >= static_cast<int32>(IesPhotometricType::TypeC) &&
        photometric <= static_cast<int32>(IesPhotometricType::TypeA)) {
        out.type = static_cast<IesPhotometricType>(photometric);
    }

    // 단위·너비·길이·높이·ballast·future·입력 watts는 읽고 버린다(UE와 같다).
    (void)IesReadInt(cursor);
    for (int32 index = 0; index < IesIgnoredHeaderFloats; ++index) {
        (void)IesReadFloat(cursor);
    }

    if (auto reserved = out.verticalAngles.TryReserve(static_cast<usize>(verticalCount));
        !reserved) {
        return reserved;
    }

    if (auto reserved = out.horizontalAngles.TryReserve(static_cast<usize>(horizontalCount));
        !reserved) {
        return reserved;
    }

    const usize total = static_cast<usize>(verticalCount) * static_cast<usize>(horizontalCount);
    if (auto reserved = out.candela.TryReserve(total); !reserved) {
        return reserved;
    }

    float previous = NumericLimits<float>::Lowest();
    for (int32 index = 0; index < verticalCount; ++index) {
        const float value = IesReadFloat(cursor);
        if (value < previous) {
            return fail("V Values are not in increasing order");
        }

        previous = value;
        (void)out.verticalAngles.TryPushBack(value);
    }

    previous = NumericLimits<float>::Lowest();
    for (int32 index = 0; index < horizontalCount; ++index) {
        const float value = IesReadFloat(cursor);
        if (value < previous) {
            return fail("H Values are not in increasing order");
        }

        previous = value;
        (void)out.horizontalAngles.TryPushBack(value);
    }

    for (usize index = 0; index < total; ++index) {
        (void)out.candela.TryPushBack(IesReadFloat(cursor) * candelaMultiplier);
    }

    IesSkipWhiteSpace(cursor);
    if (!cursor.AtEnd()) {
        // 어떤 파일은 "END"로 끝난다.
        const StringView tail = IesReadLine(cursor, true);
        if (tail == "END") {
            IesSkipWhiteSpace(cursor);
        }
    }

    if (!cursor.AtEnd()) {
        return fail("Unexpected content after END.");
    }

    out.brightness = out.MaxCandela();
    if (out.brightness <= 0.0f) {
        out.brightness = IesProfileFallbackBrightness;
    }

    return Result<void>::Success();
}

Result<void> BuildIesProfileTexels(const IesProfile& profile, Span<uint16> out) noexcept {
    if (out.Size() != IesProfileTextureTexels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float maxCandela = profile.MaxCandela();
    const float inverseSize = 1.0f / static_cast<float>(IesProfileTextureSize);
    const float inverseMax = maxCandela > 0.0f ? 1.0f / maxCandela : 0.0f;
    for (uint32 y = 0; y < IesProfileTextureSize; ++y) {
        const float horizontalFraction = static_cast<float>(y) * inverseSize;
        for (uint32 x = 0; x < IesProfileTextureSize; ++x) {
            const float verticalFraction = static_cast<float>(x) * inverseSize;
            const float value = inverseMax * profile.Sample(horizontalFraction * IesHorizontalRange,
                                                            verticalFraction * IesVerticalRange);
            out[usize{y} * IesProfileTextureSize + x] = Float16::FromFloat(value).bits;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
