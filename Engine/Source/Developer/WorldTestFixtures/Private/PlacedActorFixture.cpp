#include <Core/Math/Rotator.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/World.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 위치의 복제를 시험하는 타입의 hook과 socket이다.
namespace rocks::world_fixture {

namespace {

struct PlacementHooks {
    PlacedRoot::MovedHook moved = nullptr;
    void* movedUser = nullptr;
    PlacedArm::SocketHook socket = nullptr;
    void* socketUser = nullptr;
    PlacedMount::AwakeHook mount = nullptr;
    void* mountUser = nullptr;
    PlacedMount::RegisterHook mountRegister = nullptr;
    void* mountRegisterUser = nullptr;
    PlacedActor::Hook actor = nullptr;
    void* actorUser = nullptr;
    PlacedActor::VelocityHook velocity = nullptr;
    void* velocityUser = nullptr;
    PlacedCrate::OverlapHook overlap = nullptr;
    void* overlapUser = nullptr;
    bool rootAtRegister = false;
};

PlacementHooks placementHooks;

Result<void> TellActor(PlacedActor& actor, PlacedActor::Moment moment) noexcept {
    return placementHooks.actor != nullptr
               ? placementHooks.actor(actor, moment, placementHooks.actorUser)
               : Result<void>::Success();
}

Result<void> MakeRoot(Actor& actor) noexcept {
    auto root = actor.GetWorld().AddComponent<SceneComponent>(actor.Handle());
    return root ? actor.SetRootComponent(root.Value()) : Result<void>::Failure(root.Error());
}

} // namespace

Transform PlacedArm::Grip() noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(0.0, 0.0, 50.0),
                     Vec3d::One());
}

void PlacedArm::SetSocketHook(SocketHook hook, void* user) noexcept {
    placementHooks.socket = hook;
    placementHooks.socketUser = user;
}

bool PlacedArm::HasSocket(StringView socket) const noexcept {
    return socket == StringView("Grip");
}

Result<Transform> PlacedArm::GetSocketTransform(StringView socket,
                                                TransformSpace space) const noexcept {
    if (!HasSocket(socket)) {
        return SceneComponent::GetSocketTransform(socket, space);
    }

    if (placementHooks.socket != nullptr) {
        placementHooks.socket(*this, placementHooks.socketUser);
    }

    if (space == TransformSpace::Component) {
        return Result<Transform>::Success(Grip());
    }

    auto world = TryWorldTransform();
    if (!world) {
        return world;
    }

    return Transform::TryMultiply(Grip(), world.Value());
}

void PlacedRoot::SetMovedHook(MovedHook hook, void* user) noexcept {
    placementHooks.moved = hook;
    placementHooks.movedUser = user;
}

void PlacedRoot::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    if (placementHooks.moved != nullptr) {
        placementHooks.moved(*this, placementHooks.movedUser);
    }
}

void PlacedActor::SetVelocityHook(VelocityHook hook, void* user) noexcept {
    placementHooks.velocity = hook;
    placementHooks.velocityUser = user;
}

Vec3d PlacedActor::Velocity() const noexcept {
    if (placementHooks.velocity != nullptr) {
        placementHooks.velocity(*this, placementHooks.velocityUser);
    }

    return Actor::Velocity();
}

void PlacedMount::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    placementHooks.mount = hook;
    placementHooks.mountUser = user;
}

Result<void> PlacedMount::OnAwake() noexcept {
    return placementHooks.mount != nullptr ? placementHooks.mount(*this, placementHooks.mountUser)
                                           : Result<void>::Success();
}

void PlacedMount::SetRegisterHook(RegisterHook hook, void* user) noexcept {
    placementHooks.mountRegister = hook;
    placementHooks.mountRegisterUser = user;
}

Result<void> PlacedMount::OnRegister() noexcept {
    if (placementHooks.mountRegister != nullptr) {
        placementHooks.mountRegister(*this, placementHooks.mountRegisterUser);
    }

    return PlacedArm::OnRegister();
}

void PlacedActor::SetHook(Hook hook, void* user) noexcept {
    placementHooks.actor = hook;
    placementHooks.actorUser = user;
}

void PlacedActor::OnFrameworkComponentsRegistered() noexcept {
    Actor::OnFrameworkComponentsRegistered();
    (void)TellActor(*this, Moment::Registered);
}

Result<void> PlacedActor::OnAwake() noexcept {
    return TellActor(*this, Moment::Awake);
}

void PlacedActor::OnScore() noexcept {
    (void)TellActor(*this, Moment::Score);
}

Result<void> PlacedActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto placed = context.With(&PlacedActor::arm,
                                   [](PlacedArm& value) noexcept {
                                       return value.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
                                   });
        !placed) {
        return placed;
    }

    return context.With(&PlacedActor::mount, [](PlacedMount& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 100.0, 0.0));
    });
}

Result<void> FlaggedArmActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&PlacedActor::arm,
                        [](PlacedArm& value) noexcept { return value.SetReplicated(true); });
}

void LateRootActor::SetRootAtRegister(bool atRegister) noexcept {
    placementHooks.rootAtRegister = atRegister;
}

void LateRootActor::OnFrameworkComponentsRegistered() noexcept {
    Actor::OnFrameworkComponentsRegistered();
    if (placementHooks.rootAtRegister) {
        (void)MakeRoot(*this);
    }
}

Result<void> LateRootActor::OnAwake() noexcept {
    return placementHooks.rootAtRegister ? Result<void>::Success() : MakeRoot(*this);
}

void PlacedCrate::SetOverlapHook(OverlapHook hook, void* user) noexcept {
    placementHooks.overlap = hook;
    placementHooks.overlapUser = user;
}

void PlacedCrate::OnBeginOverlap(ObjectHandle other) noexcept {
    if (placementHooks.overlap != nullptr) {
        placementHooks.overlap(*this, other, placementHooks.overlapUser);
    }
}

Result<void> PlacedCrate::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&PlacedCrate::box, [](BoxComponent& value) noexcept {
        if (auto sized = value.SetBoxExtent(Vec3d(20.0, 20.0, 20.0)); !sized) {
            return sized;
        }

        value.SetSimulatePhysics(true);
        value.SetLinearDamping(0.0f);
        // 기본 객체에는 World가 없어 켬만 따로 바꿀 수 없다.
        return value.SetCollisionProfileName("PhysicsActor");
    });
}

} // namespace rocks::world_fixture
