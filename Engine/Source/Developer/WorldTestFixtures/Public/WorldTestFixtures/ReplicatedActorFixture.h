#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

// 복제 클래스인 Actor와 Component다(Docs/Design/GameNetworking 6.22절 — 자기 복제 필드가 있다).
namespace rocks::world_fixture {

ROCKS_CLASS()
class ReplicatedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ROCKS_PROPERTY(Replicated) int32 score = 0;
};

// 자기 복제 필드는 없고 base에만 있다. 이것도 복제 클래스다.
ROCKS_CLASS()
class DerivedReplicatedActor final : public ReplicatedActor {
    ROCKS_GENERATED_BODY()

public:
    explicit DerivedReplicatedActor(Allocator& allocator) noexcept : ReplicatedActor(allocator) {
    }
};

ROCKS_CLASS()
class ReplicatedComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    void OnDestroy(EndPlayReason reason) noexcept override {
        if (onDestroy != nullptr) {
            onDestroy(*this);
        }

        Component::OnDestroy(reason);
    }

    ROCKS_PROPERTY(Replicated) int32 charge = 0;

    // 시험이 정리 hook 안에서 부를 것이다.
    ROCKS_NATIVE() void (*onDestroy)(ReplicatedComponent& component) noexcept = nullptr;
};

// 자기는 복제 클래스가 아니고 처음부터 가진 Component가 복제 클래스다.
ROCKS_CLASS()
class ReplicatedPartActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedPartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    ROCKS_PROPERTY(Subobject) ObjectRef<ReplicatedComponent> part;
};

// Actor와 함께 복제하는 소유 객체다(6.23절 — Component가 아니다).
ROCKS_CLASS()
class ReplicatedItem final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedItem(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Replicated) int32 count = 0;
};

} // namespace rocks::world_fixture
