#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantOrientationEntry.h>
#include <PlantGraph/Distribution/PlantTurnEntry.h>

namespace rocks::plant {

// 놓은 것이 향할 쪽이다(Docs/Design/Foliage 17.14절 — UE FPVDistributionVectorParams). 적힌
// 차례대로 건다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantOrientationSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantOrientationSettings(Allocator& allocator) noexcept
        : aims(allocator), faces(allocator), turns(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantOrientationSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantOrientationSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Orientation",
                   Help = "Points the instance at the tip of a branch along the branch.")
    bool isTipAimAligned = true;
    ROCKS_PROPERTY(Edit, Category = "Orientation",
                   Help = "Turns the instance one after another to point in these directions.")
    Array<PlantOrientationEntry> aims;
    ROCKS_PROPERTY(Edit, Category = "Orientation",
                   Help = "Turns the face of the instance at the tip of a branch to the up "
                          "direction of the branch.")
    bool isTipFaceAligned = true;
    ROCKS_PROPERTY(Edit, Category = "Orientation",
                   Help = "Turns the face of the instance one after another to these directions.")
    Array<PlantOrientationEntry> faces;
    ROCKS_PROPERTY(Edit, Category = "Orientation", Help = "Random turns after all others.")
    Array<PlantTurnEntry> turns;
};

} // namespace rocks::plant
