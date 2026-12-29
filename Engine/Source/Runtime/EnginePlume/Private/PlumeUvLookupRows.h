#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <PlumeVm/PlumeVmExternal.h>

// 메시 포트 UV 찾기 VM 행 함수다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "VM
// 함수", 09.21.8-Pu8g4UvMapping.ko.md — UE VMGetTriangleCoordAtUV·VMGetTriangleCoordInAabb).
// StaticMesh·SkeletalMesh 포트가 같은 찾기를 쓰고 출력 칸 배치만 다르다: StaticMesh는 Triangle·
// BaryCoord·IsValid 차례, SkeletalMesh는 Coord(PlumeMeshTriCoordinate — BaryCoord float 먼저 다음
// Tri)·IsValid다. 입력은 둘 다 Enabled(int 0)·UV(float 1–2)·Tolerance(float 3) 또는 Enabled·
// UvMin(1–2)·UvMax(3–4)다.
//
// 사용 예(포트 행 함수):
//   constexpr PlumeUvLookupSlots Slots{0, 1, 4};
//   return PlumeUvLookupAtRows(context, StateOf(context).uvMapping.Get(), Slots);
namespace rocks {

class PlumeMeshUvMapping;

// UV 찾기 출력 칸 번호다(VM 출력 slot — int 삼각형, float 무게중심 셋의 첫 칸, int IsValid).
struct PlumeUvLookupSlots {
    uint32 triangle = 0;
    uint32 bary = 0;
    uint32 valid = 0;
};

// double 무게중심 성분 하나를 float로 줄인다(찾기 결과 칸 — UE FVector3f(BaryCoordD)). float 범위
// 밖 유한 값은 ±최대 float로 자른다(UE는 그대로 줄여 범위 밖이 UB다 — 넓이가 아주 작은 삼각형과 큰
// box에서 나온다, PUD385). ±inf와 NaN은 그대로 둔다(double → float 변환이 정의된 값이고 UE와 같다).
//
// 사용 예: PlumeUvBaryToFloat(1e300) == NumericLimits<float>::Max().
inline float PlumeUvBaryToFloat(double value) noexcept {
    constexpr double Largest = static_cast<double>(NumericLimits<float>::Max());
    constexpr double Finite = NumericLimits<double>::Max();
    if (value > Largest && value <= Finite) {
        return NumericLimits<float>::Max();
    }

    if (value < -Largest && value >= -Finite) {
        return -NumericLimits<float>::Max();
    }

    return static_cast<float>(value);
}

// mapping(없으면 모든 행 −1·0·거짓)에서 Enabled 행마다 UV ± Tolerance 안 첫 삼각형을 찾는다.
ErrorCode PlumeUvLookupAtRows(const PlumeVmExternalContext& context,
                              const PlumeMeshUvMapping* mapping,
                              const PlumeUvLookupSlots& slots) noexcept;

// mapping(없으면 모든 행 −1·0·거짓)에서 Enabled 행마다 UV 상자와 겹치는 첫 삼각형을 찾는다.
ErrorCode PlumeUvLookupInAabbRows(const PlumeVmExternalContext& context,
                                  const PlumeMeshUvMapping* mapping,
                                  const PlumeUvLookupSlots& slots) noexcept;

} // namespace rocks
