#include <Core/Math/Float3Packed.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::test {
namespace math_float3_packed_tests_file {

namespace {

// 채널 bit 위치와 폭이다(x 0–10, y 11–21, z 22–31).
constexpr uint32 ShiftY = 11;
constexpr uint32 ShiftZ = 22;
constexpr uint32 Float11Codes = 1u << 11;
constexpr uint32 Float10Codes = 1u << 10;
constexpr uint32 Float11ExponentAllOnes = 0x7c0u;
constexpr uint32 Float10ExponentAllOnes = 0x3e0u;

float Bits(uint32 value) noexcept {
    return platform::BitCast<float>(value);
}

uint32 PackX(float value) noexcept {
    return Float3Packed::FromVector(Vec3(value, 0.0f, 0.0f)).bits & (Float11Codes - 1u);
}

uint32 PackZ(float value) noexcept {
    return (Float3Packed::FromVector(Vec3(0.0f, 0.0f, value)).bits >> ShiftZ) & (Float10Codes - 1u);
}

// 독립 oracle: 지수 e·가수 m 저장 값의 실제 값이다(e = 0은 비정규 m / 2^bits × 2^-14).
double OracleValue(uint32 code, uint32 mantissaBits) noexcept {
    const uint32 exponent = code >> mantissaBits;
    const uint32 mantissa = code & ((1u << mantissaBits) - 1u);
    const double scale = static_cast<double>(1u << mantissaBits);
    if (exponent == 0) {
        return static_cast<double>(mantissa) / scale * (1.0 / 16384.0);
    }

    double power = 1.0;
    for (int32 step = 15; step < static_cast<int32>(exponent); ++step) {
        power *= 2.0;
    }

    for (int32 step = static_cast<int32>(exponent); step < 15; ++step) {
        power *= 0.5;
    }

    return (1.0 + static_cast<double>(mantissa) / scale) * power;
}

} // namespace

// 유한한 저장 값은 모두 float로 정확히 풀리고 다시 묶으면 같은 bit다(x·y float11, z float10).
TEST(Float3Packed_EveryFiniteCodeRoundTrips) {
    for (uint32 code = 0; code < Float11ExponentAllOnes; ++code) {
        const Float3Packed packed = Float3Packed::FromBits(code | (code << ShiftY));
        const Vec3 value = packed.ToVector();
        CHECK(static_cast<double>(value.x) == OracleValue(code, 6));
        CHECK(static_cast<double>(value.y) == OracleValue(code, 6));
        CHECK(Float3Packed::FromVector(value).bits == packed.bits);
    }

    for (uint32 code = 0; code < Float10ExponentAllOnes; ++code) {
        const Float3Packed packed = Float3Packed::FromBits(code << ShiftZ);
        const Vec3 value = packed.ToVector();
        CHECK(static_cast<double>(value.z) == OracleValue(code, 5));
        CHECK(Float3Packed::FromVector(value).bits == packed.bits);
    }
}

// 기본 값과 bit 배치다(1.0 = 지수 15, 가수 0).
TEST(Float3Packed_KnownValuesAndLayout) {
    CHECK(PackX(1.0f) == (15u << 6));
    CHECK(PackZ(1.0f) == (15u << 5));
    const Float3Packed packed = Float3Packed::FromVector(Vec3(1.0f, 2.0f, 0.5f));
    CHECK(packed.bits == ((15u << 6) | ((16u << 6) << ShiftY) | ((14u << 5) << ShiftZ)));
    CHECK(packed.ToVector() == Vec3(1.0f, 2.0f, 0.5f));
    CHECK(Float3Packed{}.ToVector() == Vec3(0.0f, 0.0f, 0.0f));
}

// 가수는 짝수 쪽 반올림이다(두 값 사이 정확히 가운데면 가수가 짝수인 쪽).
TEST(Float3Packed_RoundToNearestEven) {
    // float11: 1 + 1/128은 1(m 0)과 1 + 1/64(m 1) 사이 가운데 → m 0.
    CHECK(PackX(1.0f + 1.0f / 128.0f) == (15u << 6));
    // 1 + 3/128은 m 1과 m 2 사이 가운데 → m 2.
    CHECK(PackX(1.0f + 3.0f / 128.0f) == ((15u << 6) | 2u));
    // 가운데보다 조금 크면 위로 간다.
    CHECK(PackX(Bits(platform::BitCast<uint32>(1.0f + 1.0f / 128.0f) + 1u)) == ((15u << 6) | 1u));
    // float10: 1 + 1/64는 m 0과 m 1(1 + 1/32) 사이 가운데 → m 0.
    CHECK(PackZ(1.0f + 1.0f / 64.0f) == (15u << 5));
}

// 음수·무한·NaN·넘침·비정규 규칙이다(UE FFloat3Packed와 같다).
TEST(Float3Packed_SpecialValues) {
    using platform::PlatformMath;
    const float infinity = PlatformMath::Infinity<float>();
    CHECK(PackX(-1.0f) == 0u);
    CHECK(PackX(-0.0f) == 0u);
    CHECK(PackX(-infinity) == 0u);
    CHECK(PackX(infinity) == Float11ExponentAllOnes);
    CHECK(PackZ(infinity) == Float10ExponentAllOnes);
    // NaN은 지수가 모두 1이고 가수가 0이 아니다.
    const uint32 nanX = PackX(PlatformMath::QuietNaN<float>());
    CHECK((nanX & Float11ExponentAllOnes) == Float11ExponentAllOnes);
    CHECK((nanX & 0x3fu) != 0u);
    const uint32 nanZ = PackZ(PlatformMath::QuietNaN<float>());
    CHECK((nanZ & Float10ExponentAllOnes) == Float10ExponentAllOnes);
    CHECK((nanZ & 0x1fu) != 0u);
    const float unpackedNaN = Float3Packed::FromBits(nanX).ToVector().x;
    CHECK(unpackedNaN != unpackedNaN);
    CHECK(Float3Packed::FromBits(Float11ExponentAllOnes).ToVector().x == infinity);
    // 최댓값보다 크면 최댓값이다(Inf가 아니다).
    CHECK(PackX(70000.0f) == 0x7bfu);
    CHECK(PackZ(70000.0f) == 0x3dfu);
    CHECK(Float3Packed::FromBits(0x7bfu).ToVector().x == Float3Packed::MaxFloat11);
    CHECK(Float3Packed::FromBits(0x3dfu << ShiftZ).ToVector().z == Float3Packed::MaxFloat10);
    // 2^-15는 float11 비정규 m 32, 가장 작은 비정규의 반보다 작으면 0이다.
    CHECK(PackX(1.0f / 32768.0f) == 32u);
    CHECK(PackX(1.0f / 4194304.0f) == 0u);
}

// 2^-46 미만은 비정규 shift가 32 이상이라 UE 코드로는 정의되지 않은 동작이다. Rocks는 0이다
// (x86 shift & 31 결과 — 2^-47 → 32, 2^-46 → 64 — 가 아니다).
TEST(Float3Packed_TinyValuesAreZero) {
    const float tiny[] = {Bits(0x29000000u),
                          Bits(0x28800000u),
                          Bits(0x28000000u),
                          Bits(0x00800000u),
                          Bits(0x00000001u),
                          Bits(0x007fffffu),
                          0.0f};
    for (const float value : tiny) {
        CHECK(PackX(value) == 0u);
        CHECK(PackZ(value) == 0u);
    }

    // shift 23(2^-37)까지는 그대로 반올림해 0이고, 가장 작은 float11 비정규(2^-20)는 1이다.
    CHECK(PackX(Bits(0x2d000000u)) == 0u);
    CHECK(PackX(1.0f / 1048576.0f) == 1u);
}

} // namespace math_float3_packed_tests_file

} // namespace rocks::test
