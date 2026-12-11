#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <WorldIntegration/Components/LodSyncOption.h>

namespace rocks {

// LodSyncComponent가 LOD를 맞출 컴포넌트 하나다(UE FComponentSync — Docs/Design/EngineRuntime
// 38.12절). component는 같은 Actor 안 컴포넌트의 객체 이름이다(예: "SkeletalMeshComponent_0").
//
// 사용 예:
//   LodSyncTarget body(allocator);
//   (void)body.component.TryAssign("Body");
//   body.option = LodSyncOption::Drive;
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API LodSyncTarget {
    ROCKS_GENERATED_BODY()

    explicit LodSyncTarget(Allocator& allocator) noexcept : component(allocator) {
    }

    // other를 깊게 복사한다(실패하면 그대로). 오류: 할당 실패.
    Result<void> TryCopyFrom(const LodSyncTarget& other) noexcept;

    ROCKS_PROPERTY() String component;
    ROCKS_PROPERTY() LodSyncOption option = LodSyncOption::Drive;
};

} // namespace rocks
