#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

// 레벨에 놓인 다른 객체를 가리키는 복제 Actor다(Docs/Design/GameNetworking 6.58절).
namespace rocks::world_fixture {

// 복제하지 않는 멤버가 함께 든 값이다.
ROCKS_STRUCT()
struct PlacedWire {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() WeakObjectRef<Object> target;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) WeakObjectRef<Object> note;
#endif
};

ROCKS_CLASS()
class PlacedSwitch final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PlacedSwitch(Allocator& allocator) noexcept : Actor(allocator), doors(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnDoor") WeakObjectRef<Object> door;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 8) Array<WeakObjectRef<Object>> doors;
    ROCKS_PROPERTY(Replicated) PlacedWire wire;
    ROCKS_PROPERTY(Replicated) int32 count = 0;
    // 복제하지 않는다.
    ROCKS_PROPERTY() WeakObjectRef<Object> memo;

    // door를 받았다고 알린 수다.
    ROCKS_NATIVE() uint32 doorCalls = 0;

private:
    void OnDoor() noexcept {
        ++doorCalls;
    }
};

} // namespace rocks::world_fixture
