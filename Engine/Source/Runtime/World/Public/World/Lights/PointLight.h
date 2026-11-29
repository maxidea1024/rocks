#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Actor.h>
#include <World/Lights/Light.h>

namespace rocks {

// 점 광원 Actor다(UE APointLight). root는 PointLightComponent다.
ROCKS_CLASS()
class ROCKS_WORLD_API PointLight : public Light {
    ROCKS_GENERATED_BODY()

public:
    explicit PointLight(Allocator& allocator) noexcept : Light(allocator) {
    }

    // 선언 root PointLightComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면
    // null).
    ObjectHandle LightComponentHandle() const noexcept override {
        return pointLightComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<PointLightComponent> pointLightComponent;
};

} // namespace rocks
