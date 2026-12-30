#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/WorldGravity.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 물리 볼륨이다(Docs/Design/EngineRuntime 35.14절 — UE APhysicsVolume, PhysicsVolume.cpp).
namespace rocks {

Result<void> PhysicsVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE 기본 brush(200 cm 정육면체)와 같은 크기다. profile은 Shape 기본 OverlapAllDynamic이다(UE
    // 생성자와 같다).
    return context.With(&PhysicsVolume::collisionComponent, [](BoxComponent& shape) noexcept {
        return shape.SetBoxExtent(
            Vec3d(DefaultVolumeHalfExtent, DefaultVolumeHalfExtent, DefaultVolumeHalfExtent));
    });
}

PhysicsVolumeProperties PhysicsVolume::Properties() const noexcept {
    PhysicsVolumeProperties properties;
    properties.terminalVelocity = terminalVelocity_;
    properties.fluidFriction = fluidFriction_;
    properties.waterVolume = waterVolume_;
    properties.priority = priority_;
    return properties;
}

Result<void> PhysicsVolume::SetTerminalVelocity(double terminalVelocity) noexcept {
    if (!math::IsFinite(terminalVelocity)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    terminalVelocity_ = terminalVelocity;
    return Result<void>::Success();
}

Result<void> PhysicsVolume::SetFluidFriction(double fluidFriction) noexcept {
    if (!math::IsFinite(fluidFriction)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fluidFriction_ = fluidFriction;
    return Result<void>::Success();
}

bool PhysicsVolume::IsOverlapInVolume(const SceneComponent& component) const noexcept {
    // UE IsOverlapInVolume(PhysicsVolume.cpp:107).
    if (physicsOnContact_) {
        return true;
    }

    const ObjectHandle root = RootComponent();
    if (root.IsNull() || !HasWorld()) {
        return true;
    }

    World& world = GetWorld();
    auto primitive = world.With<PrimitiveComponent>(root, [](PrimitiveComponent&) noexcept {});
    if (!primitive) {
        // root Primitive가 없으면 안으로 본다(UE의 오래된 동작).
        return true;
    }

    const Vec3d location = component.WorldLocation();
    auto distance = world.With<ShapeComponent>(root, [&location](ShapeComponent& shape) noexcept {
        return shape.TryDistanceToShape(location);
    });
    return distance && distance.Value() <= 0.0;
}

bool PhysicsVolume::OverlapsPointQuery(const Vec3d& point,
                                       CollisionChannel channel) const noexcept {
    const ObjectHandle root = RootComponent();
    if (root.IsNull() || !HasWorld()) {
        return false;
    }

    // 질의 응답은 UE 기본(모두 Block)이라 결과는 root의 channel 응답이다. 막음은 무시한다.
    auto inside =
        GetWorld().With<ShapeComponent>(root, [&point, channel](ShapeComponent& shape) noexcept {
            auto resolved = shape.TryResolveCollision();
            if (!resolved || !CollisionEnabledHasQuery(resolved.Value().collisionEnabled) ||
                resolved.Value().responses.Get(channel) != CollisionResponse::Overlap) {
                return false;
            }

            auto distance = shape.TryDistanceToShape(point);
            return distance && distance.Value() <= 0.0;
        });
    return inside && inside.Value();
}

double PhysicsVolume::GravityZ() const noexcept {
    return HasWorld() ? GetWorld().GravityZ() : DefaultGravityZ;
}

Result<void> PhysicsVolume::OnFrameworkPostAwake() noexcept {
    // 저장·편집으로 들어온 비유한 값은 기본값으로 둔다(setter를 거치지 않은 값).
    if (!math::IsFinite(terminalVelocity_) || !math::IsFinite(fluidFriction_)) {
        Log::Warning(LogWorld, "Physics volume has a non-finite terminal velocity or fluid "
                               "friction; using the defaults");
        terminalVelocity_ = DefaultPhysicsVolumeTerminalVelocity;
        fluidFriction_ = DefaultPhysicsVolumeFluidFriction;
    }

    if (auto added = GetWorld().AddPhysicsVolume(Handle()); !added) {
        // 목록 밖 볼륨도 겹침 장부로는 골라진다. 목록이 비어 보이면 기본 볼륨 지름길을 탄다.
        Log::Warning(LogWorld, "Physics volume could not be registered with the world");
    }

    return Result<void>::Success();
}

void PhysicsVolume::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    // UE EndPlay(PhysicsVolume.cpp:57): 목록에서 빼고, 파괴·Level 내림이면 이 볼륨을 후보에서 뺀
    // 채 root와 겹친 컴포넌트의 볼륨을 다시 고른다(World 전환·종료는 다시 고르지 않는다).
    World& world = GetWorld();
    world.RemovePhysicsVolume(Handle());
    if (reason != EndPlayReason::Destroyed && reason != EndPlayReason::RemovedFromWorld) {
        return;
    }

    leavingWorld_ = true;
    const ObjectHandle root = RootComponent();
    if (root.IsNull()) {
        return;
    }

    // 다시 고르기가 장부를 바꾸므로 복사본으로 돈다.
    touchingComponents_.Clear();
    auto copied = world.With<PrimitiveComponent>(root, [this](PrimitiveComponent& shape) noexcept {
        return touchingComponents_.TryAppend(shape.OverlappingComponents());
    });
    if (!copied) {
        Log::Warning(LogWorld, "Physics volume could not refresh the components touching it");
        return;
    }

    for (const ObjectHandle component : touchingComponents_) {
        (void)world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
            if (scene.ShouldUpdatePhysicsVolume()) {
                scene.UpdatePhysicsVolume(true);
            }
        });
    }
}

PhysicsVolumeProperties ResolvePhysicsVolume(World& world, ObjectHandle volume) noexcept {
    if (volume.IsNull()) {
        return DefaultPhysicsVolumeProperties();
    }

    auto properties = world.With<PhysicsVolume>(
        volume, [](PhysicsVolume& value) noexcept { return value.Properties(); });
    return properties ? properties.Value() : DefaultPhysicsVolumeProperties();
}

} // namespace rocks
