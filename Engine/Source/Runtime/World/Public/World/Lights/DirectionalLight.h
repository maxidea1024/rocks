#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Actor.h>
#include <World/Lights/Light.h>

namespace rocks {

// 방향광 Actor다(UE ADirectionalLight). root는 DirectionalLightComponent이고 상대 회전은 pitch
// −46°다.
ROCKS_CLASS()
class ROCKS_WORLD_API DirectionalLight : public Light {
    ROCKS_GENERATED_BODY()

public:
    // 새 root의 기본 pitch(도, UE Light.cpp:245)다.
    static constexpr double DefaultPitchDegrees = -46.0;

    explicit DirectionalLight(Allocator& allocator) noexcept : Light(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체에 작용하므로 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    // 선언 root DirectionalLightComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle LightComponentHandle() const noexcept override {
        return directionalLightComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<DirectionalLightComponent> directionalLightComponent;
};

} // namespace rocks
