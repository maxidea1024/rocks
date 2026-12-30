#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/WorldSettings.h>

// 다른 객체를 강하게도 약하게도 가리키며 복제하는 것들이다(Docs/Design/GameNetworking 6.59절
// "인스턴스 안의 참조"). held는 뒤에 채울 수 없는 자리이고 aim은 채울 수 있는 자리다.
namespace rocks::world_fixture {

ROCKS_CLASS()
class ReplicatedHolderActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedHolderActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated) ObjectRef<Object> held;
};

// component가 담은 객체다. 복제 지정자가 있어도 서버는 이런 객체를 보내지 않는다.
ROCKS_CLASS()
class ReplicatedHolderNote final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedHolderNote(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Replicated) ObjectRef<Object> held;
};

ROCKS_CLASS()
class ReplicatedHolderComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY(Replicated) ObjectRef<Object> held;
    ROCKS_PROPERTY(Replicated) WeakObjectRef<Object> aim;
    // 복제하지 않는다.
    ROCKS_PROPERTY() WeakObjectRef<Object> memo;
    ROCKS_PROPERTY() ObjectRef<Object> note;
};

// 레벨과 함께만 없어지는 Actor가 복제하는 참조를 담은 것이다.
ROCKS_CLASS()
class ReplicatedHolderSettings final : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedHolderSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }

    ROCKS_PROPERTY(Replicated) WeakObjectRef<Object> aim;
    // 복제하지 않는다.
    ROCKS_PROPERTY() WeakObjectRef<Object> memo;
};

} // namespace rocks::world_fixture
