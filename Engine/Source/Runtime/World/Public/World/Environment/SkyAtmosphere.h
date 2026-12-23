#pragma once

#include <Meta/Annotations.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Actor.h>

namespace rocks {

// 대기 Actor다(UE ASkyAtmosphere — Docs/Design/EngineRuntime 27.1절). root는
// SkyAtmosphereComponent다. 환경 Actor는 광원 Actor와 같은 규칙으로 PreAwake에서 root를 만든다(같은
// 타입 root는 재사용, 다른 타입은 Spawn이 InvalidArgument — 24.2.5절). 데이터만 있다: 렌더 연결
// 전에는 그리지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API SkyAtmosphere : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit SkyAtmosphere(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체에 작용하므로 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 선언 root SkyAtmosphereComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면
    // null).
    ObjectHandle SkyAtmosphereComponentHandle() const noexcept {
        return skyAtmosphereComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SkyAtmosphereComponent> skyAtmosphereComponent;
};

} // namespace rocks
