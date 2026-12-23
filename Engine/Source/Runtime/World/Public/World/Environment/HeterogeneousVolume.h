#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>

namespace rocks {

// 이종 볼륨 Actor다(UE AHeterogeneousVolume — Info actor, Docs/Design/Renderer 47.5a절 HV1). root는
// HeterogeneousVolumeComponent다. UE 배치 목록에는 없다(PlacementModeModule 시각 효과 분류 — Rocks
// 배치 목록도 넣지 않는다).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API HeterogeneousVolume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit HeterogeneousVolume(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체에 작용하므로 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 선언 root HeterogeneousVolumeComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle HeterogeneousVolumeComponentHandle() const noexcept {
        return heterogeneousVolumeComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root)
    ObjectRef<HeterogeneousVolumeComponent> heterogeneousVolumeComponent;
};

} // namespace rocks
