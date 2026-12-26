#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetComponentState.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks::net {

NetComponentState::NetComponentState(Allocator&) noexcept {
}

NetComponentState::~NetComponentState() noexcept = default;

void NetComponentState::SetTarget(ObjectHandle component, uint32 declaredIndex) noexcept {
    target = component;
    declared = static_cast<uint16>(declaredIndex);
    part = WeakObjectRef<Component>(declaredIndex == NotDeclared ? component : ObjectHandle{});
    ROCKS_NET_DIRTY(declared);
    ROCKS_NET_DIRTY(part);
}

void NetComponentState::SetPlacement(const NetPlacement& next) noexcept {
    if (!(placement == next)) {
        placement = next;
        ROCKS_NET_DIRTY(placement);
    }
}

void NetComponentState::SetShown(const NetComponentShown& next) noexcept {
    if (visible != next.visible) {
        visible = next.visible;
        ROCKS_NET_DIRTY(visible);
    }

    if (hiddenInGame != next.hiddenInGame) {
        hiddenInGame = next.hiddenInGame;
        ROCKS_NET_DIRTY(hiddenInGame);
    }

    if (enabled != next.enabled) {
        enabled = next.enabled;
        ROCKS_NET_DIRTY(enabled);
    }
}

} // namespace rocks::net
