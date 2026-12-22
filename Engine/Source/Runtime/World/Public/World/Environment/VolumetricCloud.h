#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/Environment/VolumetricCloudComponent.h>

namespace rocks {

// 볼륨 구름 Actor다(UE AVolumetricCloud — Info actor, Docs/Design/Renderer 44.5a절 VC1). root는
// VolumetricCloudComponent다. 배치 목록 "VolumetricCloud" 항목이 만든다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API VolumetricCloud : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit VolumetricCloud(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체에 작용하므로 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 선언 root VolumetricCloudComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle VolumetricCloudComponentHandle() const noexcept {
        return volumetricCloudComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<VolumetricCloudComponent> volumetricCloudComponent;
};

} // namespace rocks
