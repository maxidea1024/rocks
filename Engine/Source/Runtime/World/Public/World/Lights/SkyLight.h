#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Actor.h>
#include <World/Lights/Light.h>

namespace rocks {

// 하늘광 Actor다(UE ASkyLight — UE는 AInfo 파생, Rocks에는 Info가 없어 Light 파생이다). root는
// SkyLightComponent다(Mobility는 컴포넌트 기본 Stationary).
ROCKS_CLASS()
class ROCKS_WORLD_API SkyLight : public Light {
    ROCKS_GENERATED_BODY()

public:
    explicit SkyLight(Allocator& allocator) noexcept : Light(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체에 작용하므로 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 선언 root SkyLightComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면
    // null).
    ObjectHandle LightComponentHandle() const noexcept override {
        return skyLightComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SkyLightComponent> skyLightComponent;
};

} // namespace rocks
