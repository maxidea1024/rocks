#include <Core/Math/Float3Packed.h>

#include <Platform/Memory.h>

namespace rocks {
namespace {

// float32 bit 무리다.
constexpr uint32 Float3PackedSignBit = 0x80000000u;
constexpr uint32 Float3PackedAbsMask = ~Float3PackedSignBit;
constexpr uint32 Float3PackedExponentMask = 0x7f800000u;
constexpr uint32 Float3PackedMantissaMask = 0x007fffffu;
constexpr uint32 Float3PackedImplicitBit = 0x00800000u;
constexpr uint32 Float3PackedMantissaShift = 23;

// float32 지수 bias 127과 작은 부동소수 지수 bias 15의 차이(112)를 지수 자리에서 빼는 값이다
// (0xC8000000 = −112 << 23, 32 bit 감싸기).
constexpr uint32 Float3PackedRebias = 0xc8000000u;
constexpr uint32 Float3PackedExponentBiasDelta = 112;

// 정규 작은 부동소수의 가장 작은 float32 bit(2^-14)다. 이보다 작으면 비정규 값이다.
constexpr uint32 Float3PackedSmallestNormal = 0x38800000u;
// 비정규 변환의 shift 기준(113 = 127 − 14)이다.
constexpr uint32 Float3PackedDenormalShiftBase = 113;
// 이 이상 밀면 implicit bit(2^23)까지 모두 빠져 0이다(가수 23 bit + implicit bit 하나).
constexpr uint32 Float3PackedDenormalShiftZero = 24;

// 채널 하나의 배치다(float11은 가수 6 bit, float10은 5 bit).
struct Float3PackedChannel {
    uint32 mantissaBits;
    // 가수를 float32 가수 자리에서 잘라 낼 shift(23 − mantissaBits)다.
    uint32 dropShift;
    // 표현할 수 있는 최댓값보다 큰 float32 bit의 하한(이 값을 넘으면 최댓값)이다.
    uint32 overflowAbove;
    // 지수가 모두 1인 값(Inf·NaN 표지)과 최댓값의 저장 bit다.
    uint32 infinity;
    uint32 maxFinite;
    // 채널 저장 bit 마스크다.
    uint32 mask;
};

constexpr Float3PackedChannel Float11Channel{6, 17, 0x477e0000u, 0x7c0u, 0x7bfu, 0x7ffu};
constexpr Float3PackedChannel Float10Channel{5, 18, 0x477c0000u, 0x3e0u, 0x3dfu, 0x3ffu};

// bit 위치(x 0, y 11, z 22)다.
constexpr uint32 Float3PackedShiftY = 11;
constexpr uint32 Float3PackedShiftZ = 22;
// 저장 채널의 지수 bit 수와 Inf·NaN 지수다.
constexpr uint32 Float3PackedExponentBits = 5;
constexpr uint32 Float3PackedExponentAllOnes = 0x1fu;

uint32 PackFloat3PackedChannel(float value, const Float3PackedChannel& channel) noexcept {
    const uint32 raw = platform::BitCast<uint32>(value);
    const uint32 sign = raw & Float3PackedSignBit;
    uint32 magnitude = raw & Float3PackedAbsMask;
    const uint32 mantissaMask = (1u << channel.mantissaBits) - 1u;
    if ((magnitude & Float3PackedExponentMask) == Float3PackedExponentMask) {
        // Inf·NaN이다. NaN은 가수 bit를 접어 남기고(UE 규칙 그대로), −Inf는 0이다(음수 없음).
        if ((magnitude & Float3PackedMantissaMask) != 0) {
            const uint32 folded =
                channel.mantissaBits == Float11Channel.mantissaBits
                    ? ((magnitude >> 17) | (magnitude >> 11) | (magnitude >> 6) | magnitude)
                    : ((magnitude >> 18) | (magnitude >> 13) | (magnitude >> 3) | magnitude);
            return channel.infinity | (folded & mantissaMask);
        }

        return sign != 0 ? 0u : channel.infinity;
    }

    if (sign != 0) {
        // 음수는 0이다(부호 없는 형식).
        return 0u;
    }

    if (magnitude > channel.overflowAbove) {
        return channel.maxFinite;
    }

    if (magnitude < Float3PackedSmallestNormal) {
        // 비정규 값이다.
        const uint32 shift =
            Float3PackedDenormalShiftBase - (magnitude >> Float3PackedMantissaShift);
        // UE PackedVector.cpp:47–51은 shift를 거르지 않아 2^-46 미만(0·float32 비정규 포함)에서
        // 32 bit 이상 shift(정의되지 않은 동작 — x86은 shift & 31이라 2^-47이 3.05e-5가 된다)다.
        // Rocks는 수학적 결과 0으로 둔다(Docs/Design/Ignis 15.2절).
        magnitude =
            shift >= Float3PackedDenormalShiftZero
                ? 0u
                : (Float3PackedImplicitBit | (magnitude & Float3PackedMantissaMask)) >> shift;
    } else {
        magnitude += Float3PackedRebias;
    }

    // 짝수 쪽 반올림이다(반 단위 − 1에 남길 가장 낮은 bit를 더한다).
    const uint32 half = (1u << (channel.dropShift - 1u)) - 1u;
    return ((magnitude + half + ((magnitude >> channel.dropShift) & 1u)) >> channel.dropShift) &
           channel.mask;
}

float UnpackFloat3PackedChannel(uint32 stored, uint32 mantissaBits) noexcept {
    const uint32 mantissaMask = (1u << mantissaBits) - 1u;
    const uint32 exponentField = (stored >> mantissaBits) & Float3PackedExponentAllOnes;
    uint32 mantissa = stored & mantissaMask;
    if (exponentField == Float3PackedExponentAllOnes) {
        // Inf·NaN이다. UE·DirectXMath는 두 채널 모두 가수를 17 bit 올린다(z도 같다 — 그대로
        // 따른다).
        return platform::BitCast<float>(Float3PackedExponentMask | (mantissa << 17));
    }

    uint32 exponent = 0;
    if (exponentField != 0) {
        exponent = exponentField;
    } else if (mantissa != 0) {
        // 비정규 값을 float32 정규 값으로 옮긴다.
        exponent = 1;
        do {
            --exponent;
            mantissa <<= 1;
        } while ((mantissa & (1u << mantissaBits)) == 0);

        mantissa &= mantissaMask;
    } else {
        return 0.0f;
    }

    const uint32 bits = ((exponent + Float3PackedExponentBiasDelta) << Float3PackedMantissaShift) |
                        (mantissa << (Float3PackedMantissaShift - mantissaBits));
    return platform::BitCast<float>(bits);
}

static_assert(Float11Channel.mantissaBits + Float3PackedExponentBits == Float3PackedShiftY,
              "float11 is 11 bits wide");

} // namespace

Float3Packed Float3Packed::FromVector(const Vec3& value) noexcept {
    const uint32 x = PackFloat3PackedChannel(value.x, Float11Channel);
    const uint32 y = PackFloat3PackedChannel(value.y, Float11Channel);
    const uint32 z = PackFloat3PackedChannel(value.z, Float10Channel);
    return FromBits(x | (y << Float3PackedShiftY) | (z << Float3PackedShiftZ));
}

Vec3 Float3Packed::ToVector() const noexcept {
    return Vec3(UnpackFloat3PackedChannel(bits & Float11Channel.mask, Float11Channel.mantissaBits),
                UnpackFloat3PackedChannel((bits >> Float3PackedShiftY) & Float11Channel.mask,
                                          Float11Channel.mantissaBits),
                UnpackFloat3PackedChannel((bits >> Float3PackedShiftZ) & Float10Channel.mask,
                                          Float10Channel.mantissaBits));
}

} // namespace rocks
