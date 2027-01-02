#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantPaletteEntry.h>

namespace rocks::plant {

// Foliage Palette 노드의 설정이다(Docs/Design/Foliage 17.11절 — UE UPVFoliagePaletteSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantFoliagePaletteSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantFoliagePaletteSettings(Allocator& allocator) noexcept : entries(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantFoliagePaletteSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantFoliagePaletteSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Foliage",
                   Help = "Leaves, needles, flowers, or twigs of the plant.")
    Array<PlantPaletteEntry> entries;
};

} // namespace rocks::plant
