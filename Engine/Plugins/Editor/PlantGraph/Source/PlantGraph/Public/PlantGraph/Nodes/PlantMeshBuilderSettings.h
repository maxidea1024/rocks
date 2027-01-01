#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Body/PlantBranchRadiusSettings.h>
#include <PlantGraph/Body/PlantDisplacementSettings.h>
#include <PlantGraph/Body/PlantMeshDetailSettings.h>
#include <PlantGraph/Body/PlantProfileDetailSettings.h>
#include <PlantGraph/Body/PlantShapingSettings.h>
#include <PlantGraph/Body/PlantTrunkMaterialSettings.h>

namespace rocks::plant {

// Mesh Builder 노드의 설정이다(Docs/Design/Foliage 17.3절 — UE FPVMeshBuilderParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantMeshBuilderSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantMeshBuilderSettings(Allocator& allocator) noexcept
        : details(allocator), radius(allocator), shaping(allocator), profile(allocator),
          displacement(allocator), materials(allocator) {
    }

    bool HasDefaultCurves() const noexcept {
        return details.HasDefaultCurves() && profile.HasDefaultCurves() &&
               materials.HasDefaultLayer();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantMeshBuilderSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantMeshBuilderSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Mesh Details", FlattenStruct)
    PlantMeshDetailSettings details;
    ROCKS_PROPERTY(Edit, Category = "Branch Radius", FlattenStruct)
    PlantBranchRadiusSettings radius;
    ROCKS_PROPERTY(Edit, Category = "Skeleton Shaping", FlattenStruct)
    PlantShapingSettings shaping;
    ROCKS_PROPERTY(Edit, Category = "Profile Details", FlattenStruct)
    PlantProfileDetailSettings profile;
    ROCKS_PROPERTY(Edit, Category = "Displacement", FlattenStruct)
    PlantDisplacementSettings displacement;
    ROCKS_PROPERTY(Edit, Category = "Materials", FlattenStruct)
    PlantTrunkMaterialSettings materials;
};

} // namespace rocks::plant
