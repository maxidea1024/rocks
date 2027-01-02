#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantPhototropismSettings.h>

namespace rocks::plant {

// Phototropism 노드의 설정이다(Docs/Design/Foliage 16.7절): 빛 쪽으로 자라는 법과 그것을 거는
// 곳(줄기와 가지).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPhototropismNodeSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPhototropismNodeSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Applies To", DisplayName = "Trunk",
                   Help = "The trunk uses these settings.")
    bool isOnTrunk = true;
    ROCKS_PROPERTY(Edit, Category = "Applies To", DisplayName = "Branches",
                   Help = "Branches use these settings.")
    bool isOnBranches = true;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", FlattenStruct)
    PlantPhototropismSettings settings;
};

} // namespace rocks::plant
