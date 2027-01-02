#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantPhyllotaxySettings.h>

namespace rocks::plant {

// Phyllotaxy 노드의 설정이다(Docs/Design/Foliage 16.7절): 잎차례과 그것을 거는 곳(줄기, 가지, 잎).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPhyllotaxyNodeSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPhyllotaxyNodeSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Applies To", DisplayName = "Trunk",
                   Help = "The trunk uses these settings.")
    bool isOnTrunk = true;
    ROCKS_PROPERTY(Edit, Category = "Applies To", DisplayName = "Branches",
                   Help = "Branches use these settings.")
    bool isOnBranches = true;
    ROCKS_PROPERTY(Edit, Category = "Applies To", DisplayName = "Leaves",
                   Help = "Leaves use these settings.")
    bool isOnLeaves = false;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", FlattenStruct)
    PlantPhyllotaxySettings settings;
};

} // namespace rocks::plant
