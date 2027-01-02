#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.h>

// 위치와 붙이기의 복제를 시험하는 Actor다(Docs/Design/GameNetworking 6d장).
namespace rocks::world_fixture {

// socket "Grip"을 가진 component다. 자기 복제 필드는 없다.
ROCKS_CLASS()
class PlacedArm : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    // 이 component에서 본 Grip의 자리다: 위로 50 cm, Yaw 90도.
    ROCKS_WORLDTESTFIXTURES_API static Transform Grip() noexcept;

    // Grip의 자리를 물을 때마다 부르고 그 뒤에 답한다. 게임이 재정의한 GetSocketTransform이 다른
    // 것을 바꾸는 일을 만든다. 끝나면 null로 돌려놓는다.
    using SocketHook = void (*)(const PlacedArm& arm, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetSocketHook(SocketHook hook, void* user) noexcept;

    ROCKS_WORLDTESTFIXTURES_API bool HasSocket(StringView socket) const noexcept override;
    ROCKS_WORLDTESTFIXTURES_API Result<Transform>
    GetSocketTransform(StringView socket, TransformSpace space) const noexcept override;
};

// 옮겨질 때마다 시험에 알리는 루트다.
ROCKS_CLASS()
class PlacedRoot final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    // 월드 자리가 바뀌면 부른다. 끝나면 null로 돌려놓는다.
    using MovedHook = void (*)(PlacedRoot& root, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetMovedHook(MovedHook hook, void* user) noexcept;

protected:
    ROCKS_WORLDTESTFIXTURES_API void OnTransformUpdated() noexcept override;
};

// 부모와 함께 복제되는 component다.
ROCKS_CLASS()
class PlacedMount : public PlacedArm {
    ROCKS_GENERATED_BODY()

public:
    using PlacedArm::PlacedArm;

    // OnAwake가 부른다. 끝나면 null로 돌려놓는다.
    using AwakeHook = Result<void> (*)(PlacedMount& mount, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetAwakeHook(AwakeHook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    // OnRegister가 부른다. 끝나면 null로 돌려놓는다.
    using RegisterHook = void (*)(PlacedMount& mount, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetRegisterHook(RegisterHook hook, void* user) noexcept;

    ROCKS_PROPERTY(Replicated) int32 charge = 0;

protected:
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnRegister() noexcept override;
};

// 선언 subobject의 표는 base(루트), arm, mount의 차례다. 뒤의 둘은 base에 붙는다.
ROCKS_CLASS()
class PlacedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PlacedActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    // 아래의 때마다 부른다. Awake에서만 오류를 돌려줄 수 있다. 끝나면 null로 돌려놓는다.
    enum class Moment : uint8 {
        Registered, // component를 등록했다
        Awake,
        Score, // 받은 score를 알린다
    };
    using Hook = Result<void> (*)(PlacedActor& actor, Moment moment, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetHook(Hook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    // 속도를 물을 때마다 부르고 그 뒤에 읽는다. 게임이 재정의한 Velocity가 다른 것을 바꾸는 일을
    // 만든다. 끝나면 null로 돌려놓는다.
    using VelocityHook = void (*)(const PlacedActor& actor, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetVelocityHook(VelocityHook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Vec3d Velocity() const noexcept override;

    // arm을 앞으로 100 cm, mount를 옆으로 100 cm에 둔다.
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<PlacedRoot> base;
    ROCKS_PROPERTY(Subobject, AttachParent = "base") ObjectRef<PlacedArm> arm;
    ROCKS_PROPERTY(Subobject, AttachParent = "base") ObjectRef<PlacedMount> mount;
    ROCKS_PROPERTY(Replicated, OnReplicated = "OnScore") int32 score = 0;
    // 레벨에 저장하는 참조다.
    ROCKS_PROPERTY(Replicated) WeakObjectRef<Actor> door;

protected:
    ROCKS_WORLDTESTFIXTURES_API void OnFrameworkComponentsRegistered() noexcept override;

private:
    ROCKS_WORLDTESTFIXTURES_API void OnScore() noexcept;
};

// 선언한 arm이 처음부터 복제 표지를 가진 Actor다.
ROCKS_CLASS()
class FlaggedArmActor final : public PlacedActor {
    ROCKS_GENERATED_BODY()

public:
    explicit FlaggedArmActor(Allocator& allocator) noexcept : PlacedActor(allocator) {
    }

    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
};

// 보는 시각에 맞춰 쓰는 필드를 둔 Actor다.
ROCKS_CLASS()
class ShownActor final : public PlacedActor {
    ROCKS_GENERATED_BODY()

public:
    explicit ShownActor(Allocator& allocator) noexcept : PlacedActor(allocator) {
    }

    ROCKS_PROPERTY(Replicated, NetAtViewTime, OnReplicated = "OnPose") int32 pose = 0;

    ROCKS_NATIVE() int32 poseCalls = 0;

private:
    void OnPose() noexcept {
        ++poseCalls;
    }
};

// 루트를 스스로 만드는 Actor다.
ROCKS_CLASS()
class LateRootActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LateRootActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    // 거짓이면 OnAwake에서, 참이면 component를 등록할 때 만든다. 시험이 정한다.
    ROCKS_WORLDTESTFIXTURES_API static void SetRootAtRegister(bool atRegister) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

protected:
    ROCKS_WORLDTESTFIXTURES_API void OnFrameworkComponentsRegistered() noexcept override;
};

// 한 변이 40 cm인, 물리로 움직이는 상자다. 물리가 없는 World에서는 서 있다.
ROCKS_CLASS()
class PlacedCrate final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PlacedCrate(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    // 다른 Actor와 겹치기 시작하면 부른다. 끝나면 null로 돌려놓는다.
    using OverlapHook = void (*)(PlacedCrate& crate, ObjectHandle other, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetOverlapHook(OverlapHook hook, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API void OnBeginOverlap(ObjectHandle other) noexcept override;

    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> box;
};

} // namespace rocks::world_fixture
