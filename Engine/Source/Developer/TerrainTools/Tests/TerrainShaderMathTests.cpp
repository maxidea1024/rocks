// 병합 셰이더 산술 도우미 시험(Docs/Design/Terrain 5.3절·12.5절 — floor 없는 반올림).
#include "../Private/Merge/TerrainShaderMath.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_shader_math_tests_file {

namespace {

// float bit 무늬를 이 간격으로 훑는다(소수라 지수·가수 모든 자리를 고르게 지난다). 2³² / 이 값 ≈
// 100만 번이다.
constexpr uint64 ShaderMathBitStride = 4099;
constexpr uint64 ShaderMathBitPatternCount = static_cast<uint64>(NumericLimits<uint32>::Max()) + 1;

// double로 구한 참조 반올림이다: 가장 가까운 정수, 정확히 반이면 짝수 쪽. float는 double로 정확히
// 옮겨지고 floor·차이도 정확하다.
double ShaderMathReferenceRound(float value) noexcept {
    const double wide = value;
    const double below = math::Floor(wide);
    const double fraction = wide - below;
    if (fraction > 0.5) {
        return below + 1.0;
    }

    if (fraction < 0.5) {
        return below;
    }

    return math::Fmod(below, 2.0) == 0.0 ? below : below + 1.0;
}

bool ShaderMathIsNegativeZero(float value) noexcept {
    return value == 0.0f && platform::PlatformMath::SignBit(value);
}

} // namespace

// 경계값: 양수·음수 반값은 짝수 쪽, 2²³ 근처, 0 쪽 작은 음수는 −0, NaN·무한·큰 값은 그대로.
TEST(Terrain_ShaderMathRoundHalfToEvenCases) {
    using terrain_shader_math::RoundHalfToEven;
    CHECK(RoundHalfToEven(0.5f) == 0.0f);
    CHECK(RoundHalfToEven(1.5f) == 2.0f);
    CHECK(RoundHalfToEven(2.5f) == 2.0f);
    CHECK(RoundHalfToEven(3.7f) == 4.0f);
    CHECK(RoundHalfToEven(0.49999997f) == 0.0f);
    CHECK(RoundHalfToEven(-1.5f) == -2.0f);
    CHECK(RoundHalfToEven(-2.5f) == -2.0f);
    CHECK(RoundHalfToEven(-3.7f) == -4.0f);
    CHECK(ShaderMathIsNegativeZero(RoundHalfToEven(-0.5f)));
    CHECK(ShaderMathIsNegativeZero(RoundHalfToEven(-0.4f)));
    CHECK(ShaderMathIsNegativeZero(RoundHalfToEven(-0.0f)));
    CHECK(RoundHalfToEven(4194304.5f) == 4194304.0f);
    CHECK(RoundHalfToEven(4194305.5f) == 4194306.0f);
    CHECK(RoundHalfToEven(8388607.5f) == 8388608.0f);
    CHECK(RoundHalfToEven(-8388607.5f) == -8388608.0f);
    CHECK(RoundHalfToEven(8388607.0f) == 8388607.0f);
    CHECK(RoundHalfToEven(8388608.0f) == 8388608.0f);
    CHECK(RoundHalfToEven(8388609.0f) == 8388609.0f);
    CHECK(RoundHalfToEven(1e30f) == 1e30f);
    const float infinity = platform::PlatformMath::Infinity<float>();
    CHECK(RoundHalfToEven(infinity) == infinity);
    CHECK(RoundHalfToEven(-infinity) == -infinity);
    CHECK(math::IsNaN(RoundHalfToEven(platform::PlatformMath::QuietNaN<float>())));
}

// float bit 무늬를 고르게 훑어 참조 반올림과 값이 같다(0은 부호만 다를 수 있다 — 값 비교).
TEST(Terrain_ShaderMathRoundHalfToEvenSweep) {
    uint64 checked = 0;
    for (uint64 bits = 0; bits < ShaderMathBitPatternCount; bits += ShaderMathBitStride) {
        const float value = platform::BitCast<float>(static_cast<uint32>(bits));
        const float rounded = terrain_shader_math::RoundHalfToEven(value);
        if (math::IsNaN(value)) {
            CHECK(math::IsNaN(rounded));
            continue;
        }

        if (platform::PlatformMath::IsInfinite(value)) {
            CHECK(rounded == value);
            continue;
        }

        REQUIRE(static_cast<double>(rounded) == ShaderMathReferenceRound(value));
        ++checked;
    }

    CHECK(checked > ShaderMathBitPatternCount / ShaderMathBitStride / 2);
}

// unorm 쓰기: 범위 밖은 끝 byte, 반 byte 경계는 위로, byte 읽기와 쓰기는 왕복한다, floor 식과 같다.
TEST(Terrain_ShaderMathUnormToByte) {
    using terrain_shader_math::ByteToUnorm;
    using terrain_shader_math::UnormToByte;
    CHECK(UnormToByte(-1.0f) == 0);
    CHECK(UnormToByte(-0.0f) == 0);
    CHECK(UnormToByte(0.0f) == 0);
    CHECK(UnormToByte(0.5f) == 128); // 127.5 + 0.5 = 128
    CHECK(UnormToByte(1.0f) == 255); // 255 + 0.5 = 255.5
    CHECK(UnormToByte(2.0f) == 255);
    CHECK(UnormToByte(platform::PlatformMath::Infinity<float>()) == 255);
    CHECK(UnormToByte(-platform::PlatformMath::Infinity<float>()) == 0);
    for (uint32 byte = 0; byte <= NumericLimits<uint8>::Max(); ++byte) {
        CHECK(UnormToByte(ByteToUnorm(static_cast<uint8>(byte))) == byte);
    }

    // [−1.25, 1.25]의 float를 고르게 훑어 floor(clamp(v, 0, 1) · 255 + 0.5)와 같다.
    const uint32 lowBits = platform::BitCast<uint32>(0.0f);
    const uint32 highBits = platform::BitCast<uint32>(1.25f);
    constexpr uint32 UnormSweepStride = 1021;
    const float signs[] = {1.0f, -1.0f};
    for (uint32 bits = lowBits; bits <= highBits; bits += UnormSweepStride) {
        for (const float sign : signs) {
            const float value = platform::BitCast<float>(bits) * sign;
            const float clamped = math::Clamp(value, 0.0f, 1.0f);
            const float expected = math::Floor(clamped * terrain_shader_math::UnormByteMax + 0.5f);
            REQUIRE(static_cast<float>(UnormToByte(value)) == expected);
        }
    }
}

} // namespace rocks::test::terrain_shader_math_tests_file
