#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// R11G11B10F 저장 값(UE FFloat3Packed 대응 — GPU 형식 PF_FloatR11G11B10, DXGI R11G11B10_FLOAT)이다.
// 부호 없는 작은 부동소수 셋을 32 bit 하나에 담는다: x·y는 5 bit 지수 + 6 bit 가수(float11), z는 5
// bit 지수 + 5 bit 가수(float10), bit 배치는 x가 0–10, y가 11–21, z가 22–31이다. 볼륨 라이트맵
// ambient 층처럼 음수가 없는 HDR 색을 저장할 때 쓴다(연산은 float로 바꿔서 한다).
//
// 변환 규칙은 UE·DirectXMath(XMStoreFloat3PK·XMLoadFloat3PK)와 같다:
// - FromVector: 음수·−Inf는 0, +Inf는 Inf, NaN은 NaN(가수 bit를 접어 남긴다), 표현할 수 있는
// 최댓값보다
//   크면 최댓값(float11 65024, float10 64512), 작은 값은 비정규 값으로, 가수는 짝수 쪽 반올림이다.
// - ToVector: 정확하다(모든 저장 값은 float로 정확히 표현된다).
//
// 사용 예:
//   const Float3Packed packed = Float3Packed::FromVector(Vec3(1.5f, 0.25f, 8.0f));
//   const Vec3 color = packed.ToVector();   // (1.5, 0.25, 8)
struct Float3Packed {
    uint32 bits = 0;

    static constexpr Float3Packed FromBits(uint32 value) noexcept {
        Float3Packed result;
        result.bits = value;
        return result;
    }

    // value의 세 성분을 저장 값으로 바꾼다(위 규칙).
    ROCKS_CORE_API static Float3Packed FromVector(const Vec3& value) noexcept;

    // 저장 값을 float 셋으로 바꾼다.
    ROCKS_CORE_API Vec3 ToVector() const noexcept;

    friend constexpr bool operator==(const Float3Packed&, const Float3Packed&) noexcept = default;

    // float11·float10의 가장 큰 유한 값이다.
    static constexpr float MaxFloat11 = 65024.0f;
    static constexpr float MaxFloat10 = 64512.0f;
};

static_assert(sizeof(Float3Packed) == 4);

} // namespace rocks
