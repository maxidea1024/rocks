#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeBoundsCalculator.h>

namespace rocks {

class ParticleBuffer;
class PlumeDataSetLayout;

// 크기 열이 없을 때의 Sprite 크기·Ribbon 너비(cm)다(UE FNiagaraBoundsCalculatorHelper
// kDefaultSize).
inline constexpr float PlumeBoundsDefaultSpriteSize = 50.0f;

// 계산기 넓힘의 최솟값이다(UE KINDA_SMALL_NUMBER 1e-4).
inline constexpr float PlumeBoundsMinExpand = 1.0e-4f;

// 크기가 0에 가깝다고 보는 허용값이다(UE FMath::IsNearlyZero 기본 SMALL_NUMBER 1e-8 — 가까우면 1).
inline constexpr float PlumeBoundsNearlyZeroSize = 1.0e-8f;

// 이미터 하나의 경계 계산기 묶음이다(UE 이미터 BoundsCalculators — Docs/Design/Plume/08-Simulation/
// 08.19-Pu5eSpaceAndBounds.ko.md 8.19.1·8.19.4절). Bind가 서술(PlumeBoundsCalculator)의 열 이름을
// 입자 layout 열 번호로 풀어 두고, Calculate가 입자 버퍼에서 동적 경계 합을 낸다(시뮬레이션 공간 —
// 세계 공간 이미터면 세계 기준, 로컬 공간이면 소유자 기준).
// - 열 타입이 기대와 다르면 없는 열로 본다(위치 position·vec3·halfvec3, Sprite 크기 vec2·halfvec2,
//   Scale·Decal 크기 vec3·halfvec3, 너비·반경 float·half).
// - 성분 min·max는 UE FMath::Min·Max 차례로 행마다 적용한다(시작 ±FLT_MAX). half 열은 float로
//   넓혀 같은 식이다(PUD146 5 — UE int16 비교 결함을 고침).
//
// 사용 예:
//   PlumeEmitterBoundsCalculators calculators;
//   (void)calculators.Bind(descriptors, layout);
//   const PlumeBounds dynamic = calculators.Calculate(*buffer, count, relativeTransform, false);
//
// 수명: Bind 뒤에는 서술·layout을 붙잡지 않는다(열 번호만 둔다). Calculate의 buffer는 Bind에 준
// layout으로 만든 것이어야 한다.
class ROCKS_PLUME_API PlumeEmitterBoundsCalculators {
public:
    PlumeEmitterBoundsCalculators() noexcept;

    // 서술을 layout 열로 푼다(다시 부르면 바꾼다). 오류: OutOfMemory. 열이 없거나 타입이 다른 것은
    // 오류가 아니다(계산 규칙의 기본값).
    Result<void> Bind(Span<const PlumeBoundsCalculator> descriptors,
                      const PlumeDataSetLayout& layout) noexcept;

    // 계산기가 하나도 없다(UE BoundsCalculators.Num() == 0 — Dynamic 결과 무효).
    bool IsEmpty() const noexcept;

    // 계산기마다 경계를 내 합친다(UE InternalCalculateDynamicBounds). count 0이면 무효다.
    // systemTransform은 소유자의 tile 기준 상대 변환(Mesh offset 옮기기), localSpace는 이미터 공간.
    PlumeBounds Calculate(const ParticleBuffer& buffer, int32 count,
                          const Transform& systemTransform, bool localSpace) const noexcept;

private:
    struct Column {
        uint32 start = 0;
        uint32 count = 0;
        bool half = false;
        bool found = false;
    };

    struct Resolved {
        PlumeBoundsCalculatorKind kind = PlumeBoundsCalculatorKind::Sprite;
        Column position;
        Column size; // Sprite 크기·Mesh Scale·Ribbon 너비·Light 반경·Decal 크기
        Vec3d meshExtents = Vec3d::One();
        Vec3d maxLocalMeshOffset = Vec3d::Zero();
        Vec3d maxWorldMeshOffset = Vec3d::Zero();
        float radiusScale = 1.0f;
        float defaultRadius = 0.0f;
    };

    PlumeBounds CalculateOne(const Resolved& calculator, const ParticleBuffer& buffer, int32 count,
                             const Transform& systemTransform, bool localSpace) const noexcept;

    Array<Resolved> calculators_;
};

} // namespace rocks
