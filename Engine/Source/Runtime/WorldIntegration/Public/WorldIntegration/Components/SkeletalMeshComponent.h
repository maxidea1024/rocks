#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

// 스켈레탈 메시를 애니메이션하는 컴포넌트다(UE USkeletalMeshComponent — Docs/Design/EngineRuntime
// 38장). SkinnedMeshComponent의 구체 타입이다. 이 단계(CM7a)에는 자기 필드가 없다. UE 속성·
// SkeletalMeshActor·morph override는 CM7d, 단일 클립 재생·Tick은 CM7e가 더한다.
//
// 사용 예:
//   auto mesh = world.AddComponent<SkeletalMeshComponent>(actor);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLDINTEGRATION_API SkeletalMeshComponent : public SkinnedMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit SkeletalMeshComponent(Allocator& allocator) noexcept
        : SkinnedMeshComponent(allocator) {
        // UE SkeletalMeshComponent.cpp:449 SetGenerateOverlapEvents(false).
        generateOverlapEvents_ = false;
    }
};

} // namespace rocks
