#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Body/PlantShapingEntry.h>

namespace rocks::plant {

// 가지를 구불거리게 하거나 부드럽게 하는 설정이다(Docs/Design/Foliage 17.5절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantShapingSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantShapingSettings(Allocator& allocator) noexcept : entries(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantShapingSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantShapingSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Skeleton Shaping",
                   Help = "Bends of each generation. Generations without an entry stay as they "
                          "grew.")
    Array<PlantShapingEntry> entries;
};

} // namespace rocks::plant
