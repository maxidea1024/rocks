#pragma once

#include "PlumePortRandInfo.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

class PlumeVmExternalContext;

// 결정 난수 Rand3다(UE FNDIRandomInfoPolicy::Rand3 — Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절, 6.12.5절 rand3과 같은 식). v = (Seed1, Seed2, counter |
// (Seed3 << 16)) × 1664525 + 1013904223(32 bit 감김), 혼합 두 바퀴, 성분마다
// ((v >> 8) & 0xFFFFFF) × 2⁻²⁴ — [0, 1)이다.
ROCKS_ENGINEPLUME_API Vec3 PlumePortDeterministicRand3(const PlumePortRandInfo& info,
                                                       int32 counter) noexcept;

// 양 끝을 포함한 정수 범위 [min, max]의 값이다(UE TNDIRandomHelper::RandRange(int32) — min +
// int(rand × (max − min + 1))). rand는 [0, 1)이다. 폭은 int64로 센다(UE int32 max − min은 넓은
// 범위에서 넘친다 — 정의되지 않은 동작, PUD350). float 곱의 반올림에도 결과는 범위를 넘지 않게
// 자른다. min > max면 UE 식 그대로 (max + 1, min] 값이다(음수 폭의 곱을 0 쪽으로 자름 — max가
// min − 1이면 min).
ROCKS_ENGINEPLUME_API int32 PlumePortRandRange(float rand, int32 min, int32 max) noexcept;

// 삼각형 무게중심 좌표다(UE TNDIRandomHelper::RandomBarycentricCoord): s = √r.x,
// (1 − s, s(1 − r.y), r.y·s). r은 Rand2 값이다.
ROCKS_ENGINEPLUME_API Vec3 PlumePortBarycentric(Vec2 r) noexcept;

// 포트 함수 한 행의 난수다(UE FNDIRandomHelper — 9.20.6절). 결정 난수(Seed3 ≠ −1)는 부를 때마다 그
// 행 난수 카운터를 하나 쓰고(외부 함수 선언 flag PlumeVmExternalUsesRandomCounter가 있어야 한다),
// 비결정 난수는 Random01(row, k)이다 — k는 이 객체가 그 행에서 쓴 비결정 난수 차례(0부터)다. Rand는
// Rand3.x, Rand2는 Rand3.xy다(결정이면 카운터 하나, 비결정이면 차례 하나·둘).
//
// 사용 예(행마다 무작위 삼각형 무게중심):
//   for (int32 row = 0; row < context.RowCount(); ++row) {
//       PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
//       const Vec3 bary = random.RandomBarycentricCoord();
//   }
//
// 수명: context가 살아 있는 함수 호출 안에서만 쓴다. 스레드: 그 호출 스레드.
class ROCKS_ENGINEPLUME_API PlumePortRandom {
public:
    PlumePortRandom(const PlumeVmExternalContext& context, int32 row,
                    const PlumePortRandInfo& info) noexcept;

    // 입력 firstInput부터 int 셋(Seed1·Seed2·Seed3)을 row에서 읽는다.
    static PlumePortRandInfo ReadInfo(const PlumeVmExternalContext& context, uint32 firstInput,
                                      int32 row) noexcept;

    bool IsDeterministic() const noexcept;

    Vec3 Rand3() noexcept;
    Vec2 Rand2() noexcept;
    float Rand() noexcept;

    // [min, max] 정수(PlumePortRandRange)다.
    int32 RandRange(int32 min, int32 max) noexcept;

    // min + Rand × (max − min)이다(UE RandRange(float)).
    float RandRange(float min, float max) noexcept;

    Vec3 RandomBarycentricCoord() noexcept;

    // alias 표(probabilities·aliases — math::PickWeightedAlias 꼴)에서 칸 하나를 고른다. UE
    // GetEntryIndex(Rand, Rand)의 인자 평가가 오른쪽부터라 비교 난수 r1을 먼저, 칸 난수 r0를 다음에
    // 뽑는다(9.20.7절 alias 표 뽑기의 난수 차례 — PUD356). 빈 표면 난수 둘을 쓰고 −1이다.
    int32 PickAlias(Span<const float> probabilities, Span<const int32> aliases) noexcept;

private:
    float NextFraction() noexcept;

    const PlumeVmExternalContext& context_;
    int32 row_ = 0;
    PlumePortRandInfo info_;
    uint32 stream_ = 0;
};

} // namespace rocks
