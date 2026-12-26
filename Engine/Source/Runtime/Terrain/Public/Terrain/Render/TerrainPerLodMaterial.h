#pragma once

#include <Base/Types.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 지형 LOD 하나의 머티리얼 덮어쓰기다(Docs/Design/Terrain 3.10.1절 — UE
// FLandscapePerLODMaterialOverride, L/Classes/LandscapeComponent.h:288). TerrainProxy와
// TerrainComponent의 perLodOverrideMaterials 원소다. 머티리얼이 비면 그 항목은 없는 것과 같다. 같은
// LOD가 여럿이면 머티리얼이 있는 첫 항목을 쓴다.
//
// 사용 예:
//   TerrainPerLodMaterial far(allocator);
//   far.lodIndex = 3;
//   (void)far.material.TryAssign(farMaterialId, StringView());
//   (void)terrain.perLodOverrideMaterials.TryPushBack(Move(far));
ROCKS_STRUCT()
struct TerrainPerLodMaterial {
    ROCKS_GENERATED_BODY()

    explicit TerrainPerLodMaterial(Allocator& allocator) noexcept : material(allocator) {
    }

    // 이 머티리얼로 그릴 LOD 번호다(UE LODIndex, 0–8).
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "LOD Index", Min = 0, Max = 8,
                   Help = "LOD level drawn with this material.")
    int32 lodIndex = 0;

    // 머티리얼이다(UE Material — 비면 항목을 건너뛴다).
    ROCKS_PROPERTY(Edit, Category = "Material", Help = "Material used by this LOD level.")
    SoftObjectRef<MaterialBase> material;
};

} // namespace rocks
