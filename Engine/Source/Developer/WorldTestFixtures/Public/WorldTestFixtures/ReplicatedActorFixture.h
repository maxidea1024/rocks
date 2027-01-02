#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>

// 복제 클래스인 Actor와 Component다(Docs/Design/GameNetworking 6.22절 — 자기 복제 필드가 있다).
// WorldTestFixtures의 복제 Actor는 모두에게 간다(Always). 거리를 보는 시험만 필터를 바꾼다.
namespace rocks::world_fixture {

// 아래 타입들의 복제 필드가 받은 값을 알릴 때 불린다. type은 필드를 선언한 타입이다. 시험이 끝나면
// null로 돌려놓는다.
using ReplicatedHook = void (*)(Object& object, TypeId type, void* user) noexcept;
ROCKS_WORLDTESTFIXTURES_API void SetReplicatedHook(ReplicatedHook hook, void* user) noexcept;

ROCKS_CLASS()
class ReplicatedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    // OnAwake가 부른다. 시험이 hook 안에서 일을 벌일 때 쓰고, 끝나면 null로 돌려놓는다.
    using AwakeHook = Result<void> (*)(ReplicatedActor& actor, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetAwakeHook(AwakeHook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    ROCKS_PROPERTY(Replicated, OnReplicated = "OnScore") int32 score = 0;

private:
    ROCKS_WORLDTESTFIXTURES_API void OnScore() noexcept;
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
class ReplicatedComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    // OnRegister(awake가 거짓)와 OnAwake가 부른다. 끝나면 null로 돌려놓는다.
    using StartHook = Result<void> (*)(ReplicatedComponent& component, bool awake,
                                       void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetStartHook(StartHook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnRegister() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    void OnDestroy(EndPlayReason reason) noexcept override {
        if (onDestroy != nullptr) {
            onDestroy(*this);
        }

        Component::OnDestroy(reason);
    }

    ROCKS_PROPERTY(Replicated, OnReplicated = "OnCharge") int32 charge = 0;

    // 시험이 정리 hook 안에서 부를 것이다.
    ROCKS_NATIVE() void (*onDestroy)(ReplicatedComponent& component) noexcept = nullptr;

private:
    ROCKS_WORLDTESTFIXTURES_API void OnCharge() noexcept;
};

ROCKS_CLASS()
class DerivedReplicatedComponent final : public ReplicatedComponent {
    ROCKS_GENERATED_BODY()

public:
    using ReplicatedComponent::ReplicatedComponent;
};

// 자기는 복제 클래스가 아니고 처음부터 가진 Component가 복제 클래스다.
ROCKS_CLASS()
class ReplicatedPartActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedPartActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

protected:
    ROCKS_PROPERTY(Subobject) ObjectRef<ReplicatedComponent> part;
};

// 처음부터 가진 Component가 셋이고 그 가운데 plain만 복제하지 않는다. 시험이 필드를 바꾼다.
ROCKS_CLASS()
class ReplicatedPairActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedPairActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Subobject) ObjectRef<ReplicatedComponent> first;
    ROCKS_PROPERTY(Subobject) ObjectRef<SceneComponent> plain;
    ROCKS_PROPERTY(Subobject) ObjectRef<ReplicatedComponent> second;
};

// 다른 Actor를 가리키는 복제 필드가 있다. 시험이 필드를 바꾸고 표시한다.
ROCKS_CLASS()
class ReplicatedAimActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedAimActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated, Transient) WeakObjectRef<Actor> aim;
};

// 다른 Actor를 Entity ID로 가리킨다. saved는 복제하지 않는다.
ROCKS_CLASS()
class ReplicatedLinkActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedLinkActor(Allocator& allocator) noexcept
        : Actor(allocator), target(allocator), saved(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated) SoftEntityId target;
    ROCKS_PROPERTY() SoftEntityId saved;
};

// 조종하는 쪽이 예측하는 필드를 둔다. 시험이 이것에서 파생해 스텝을 넣는다.
ROCKS_CLASS()
class PredictedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PredictedActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated, Predicted, NetPrecision = 0.01) Vec3d place;
    ROCKS_PROPERTY(Replicated, Predicted, OnReplicated = "OnCharge") int32 charge = 0;

    ROCKS_NATIVE() int32 chargeCalls = 0;

private:
    void OnCharge() noexcept {
        ++chargeCalls;
    }
};

// Actor와 함께 복제하는 소유 객체다(6.23절 — Component가 아니다).
ROCKS_CLASS()
class ReplicatedItem final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedItem(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Replicated, OnReplicated = "OnCount") int32 count = 0;

private:
    ROCKS_WORLDTESTFIXTURES_API void OnCount() noexcept;
};

} // namespace rocks::world_fixture
