#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <PlantGraph/Body/PlantTrunkMaterialSettings.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Surface/PlantBarkSheet.h>

namespace rocks::plant {

// 가지 하나가 쓰는 머티리얼과 그림의 자리다.
struct PlantBranchMaterial {
    uint32 slot = 0;
    PlantMaterialTiling tiling = PlantMaterialTiling::Tile;
    float vScale = 1.0f;
    float vOffset = 0.0f;
    // 바퀴의 수다.
    float uOffset = 0.0f;
    Interval<float> uRange = Interval<float>(0.0f, 1.0f);
    // 시트의 띠를 쓰면 그것이다.
    const PlantBarkSlice* slice = nullptr;
};

// 가지마다의 머티리얼과 메시의 슬롯을 정한다(Docs/Design/Foliage 17.7절 — UE FPVMaterialSettings).
// sheet는 없어도 되고, branches보다 오래 산다. 오류: 나이로 고르는데 성장 자료가 없으면 NotReady,
// 할당 실패.
Result<void> ChooseTrunkMaterials(const PlantTrunkMaterialSettings& settings,
                                  const PlantBarkSheet* sheet, const PlantSkeleton& skeleton,
                                  Span<const float> baseRadii, Array<PlantBranchMaterial>& branches,
                                  Array<SoftObjectRef<MaterialBase>>& slots) noexcept;

} // namespace rocks::plant
