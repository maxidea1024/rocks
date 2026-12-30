#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/Actor.h>
#include <World/Lights/Light.h>

namespace rocks {

// 원뿔 광원 Actor다(UE ASpotLight). root는 SpotLightComponent이고 상대 회전은 pitch −90°(아래)다.
ROCKS_CLASS()
class ROCKS_WORLD_API SpotLight : public Light {
    ROCKS_GENERATED_BODY()

public:
    // 새 root의 기본 pitch(도, UE SpotLight.cpp:28)다.
    static constexpr double DefaultPitchDegrees = -90.0;

    explicit SpotLight(Allocator& allocator) noexcept : Light(allocator) {
    }

    // 선언 root SpotLightComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면
    // null).
    ObjectHandle LightComponentHandle() const noexcept override {
        return spotLightComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SpotLightComponent> spotLightComponent;
};

} // namespace rocks
