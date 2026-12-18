#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/LightBake/LightBakePortalComponent.h>

namespace rocks {

// 굽기 portal Actor다(UE ALightmassPortal — Docs/Design/Ignis 14.8.2절). root는
// LightBakePortalComponent(Static)이고 기본 상대 축척이 (10, 100, 100)이다(UE
// PortalComponent.cpp:20 — 단위 상자에 걸면 깊이 20 cm, 폭·높이 200 cm 창문).
ROCKS_CLASS()
class ROCKS_WORLD_API LightBakePortal : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // root 기본 상대 축척이다(UE와 같다).
    static constexpr Vec3d DefaultPortalScale{10.0, 100.0, 100.0};

    explicit LightBakePortal(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root portal 컴포넌트다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle PortalHandle() const noexcept {
        return portal.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<LightBakePortalComponent> portal;
};

} // namespace rocks
