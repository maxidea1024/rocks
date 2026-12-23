#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/Environment/LocalFogVolumeComponent.h>

namespace rocks {

// 지역 안개 볼륨 Actor다(UE ALocalFogVolume — Info actor, Docs/Design/Renderer 40.5e절 LFV1).
// root는 LocalFogVolumeComponent다. 배치 목록 "LocalFogVolume" 항목이 만든다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API LocalFogVolume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 기본은 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표 — 바꿀 수 있다).
    explicit LocalFogVolume(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 선언 root LocalFogVolumeComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle LocalFogVolumeComponentHandle() const noexcept {
        return localFogVolumeComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<LocalFogVolumeComponent> localFogVolumeComponent;
};

} // namespace rocks
