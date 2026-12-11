#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// LodSyncComponent의 컴포넌트별 LOD 대응이다(UE CustomLODMapping의 한 칸 — FLODMappingData,
// Docs/Design/EngineRuntime 38.12절). mapping[묶음 LOD]가 그 컴포넌트에 줄 LOD다. 범위 밖 묶음
// LOD는 그대로 준다.
//
// 사용 예:
//   LodSyncMapping hair(allocator);
//   (void)hair.component.TryAssign("Hair");
//   (void)hair.mapping.TryAppend({0, 0, 1, 1});   // 묶음 LOD 0·1 → 0, 2·3 → 1
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API LodSyncMapping {
    ROCKS_GENERATED_BODY()

    explicit LodSyncMapping(Allocator& allocator) noexcept
        : component(allocator), mapping(allocator) {
    }

    // other를 깊게 복사한다(실패하면 그대로). 오류: 할당 실패.
    Result<void> TryCopyFrom(const LodSyncMapping& other) noexcept;

    ROCKS_PROPERTY() String component;
    ROCKS_PROPERTY() Array<int32> mapping;
};

} // namespace rocks
