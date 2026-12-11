#pragma once

#include <Meta/Annotations.h>
#include <Navigation/NavLinkComponent.h>
#include <World/Actor.h>

namespace rocks {

// off-mesh link를 놓는 Actor다(Docs/Design/Navigation 6.3.2절 — UE ANavLinkProxy의 PointLinks).
// 선언 root가 NavLinkComponent다. smart link(UE NavLinkCustomComponent)는 CR31이다.
//
// 사용 예:
//   auto proxy = world.SpawnActor<NavLinkProxy>(SpawnParams::At(transform));
//   world.With<NavLinkComponent>(proxy.Value()->LinkComponentHandle(),
//                                [&](NavLinkComponent& links) noexcept { ... });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_NAVIGATION_API NavLinkProxy : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NavLinkProxy(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root NavLinkComponent다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle LinkComponentHandle() const noexcept {
        return linkComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<NavLinkComponent> linkComponent;
};

} // namespace rocks
