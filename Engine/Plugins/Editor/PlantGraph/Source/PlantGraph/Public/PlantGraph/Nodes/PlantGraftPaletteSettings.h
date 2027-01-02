#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantGraftEntry.h>

namespace rocks::plant {

// Graft Palette 노드의 설정이다(Docs/Design/Foliage 17.17절 — UE UPVGraftPaletteSettings). 항목마다
// 작은 나무를 잇는 핀이 하나 있다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGraftPaletteSettings {
    ROCKS_GENERATED_BODY()

    static constexpr usize MaxEntries = 16;

    // 항목 하나로 시작한다. 메모리가 모자라면 빠진다.
    explicit PlantGraftPaletteSettings(Allocator& allocator) noexcept;

    bool HasDefaults() const noexcept {
        return !entries.IsEmpty();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGraftPaletteSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 항목이 MaxEntries보다 많거나 항목의 값이 범위를 벗어나면
    // InvalidArgument.
    static Result<void> Validate(const PlantGraftPaletteSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Graft",
        Help = "Small plants to graft, 16 at most. Connect a plant to the pin of each entry. "
               "Removing an entry moves the later entries to the pins before them.")
    Array<PlantGraftEntry> entries;
};

} // namespace rocks::plant
