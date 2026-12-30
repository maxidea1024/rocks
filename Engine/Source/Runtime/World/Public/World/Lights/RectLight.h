#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Actor.h>
#include <World/Lights/Light.h>

namespace rocks {

// 사각 면 광원 Actor다(UE ARectLight). root는 RectLightComponent다.
ROCKS_CLASS()
class ROCKS_WORLD_API RectLight : public Light {
    ROCKS_GENERATED_BODY()

public:
    explicit RectLight(Allocator& allocator) noexcept : Light(allocator) {
    }

    // 선언 root RectLightComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면
    // null).
    ObjectHandle LightComponentHandle() const noexcept override {
        return rectLightComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<RectLightComponent> rectLightComponent;
};

} // namespace rocks
