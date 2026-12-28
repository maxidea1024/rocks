#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ComponentMovers.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace component_movers {

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    const auto owner = world.With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

// OnTick이 도는 단계다. 돌지 않으면 비어 있다.
Optional<TickPhase> PhaseOf(World& world, ObjectHandle object) noexcept {
    Optional<TickPhase> phase;
    const auto read = [&phase](const auto& value) noexcept {
        if (value.GetTickSettings().tick) {
            phase = value.GetTickSettings().phase;
        }
    };
    if (!world.With<Component>(object, read)) {
        (void)world.With<Actor>(object, read);
    }

    return phase;
}

} // namespace component_movers

Result<void> CollectComponentMovers(World& world, ObjectHandle scene,
                                    Array<ObjectHandle>& out) noexcept {
    const ObjectHandle owner = component_movers::OwnerOf(world, scene);
    Result<void> result = Result<void>::Success();
    (void)world.With<Actor>(owner, [&](const Actor& actor) noexcept {
        bool hasMovement = false;
        for (const ObjectHandle component : actor.Components()) {
            const auto updated = world.With<MovementComponent>(
                component,
                [](const MovementComponent& value) noexcept { return value.UpdatedComponent(); });
            if (updated && updated.Value() == scene && result) {
                hasMovement = true;
                result = out.TryPushBack(component);
            }
        }

        // 움직임을 스스로 가져가지 않는 Actor는 이동 컴포넌트가 있어도 메시가 옮긴다.
        if (actor.RootComponent() != scene || (hasMovement && actor.ConsumesRootMotion())) {
            return;
        }

        for (const ObjectHandle component : actor.Components()) {
            if (result && world.With<SkeletalMeshComponent>(
                              component, [](const SkeletalMeshComponent&) noexcept {})) {
                result = out.TryPushBack(component);
            }
        }
    });
    return result;
}

bool CanTickBefore(World& world, ObjectHandle before, ObjectHandle after) noexcept {
    const Optional<TickPhase> first = component_movers::PhaseOf(world, before);
    const Optional<TickPhase> second = component_movers::PhaseOf(world, after);
    return first && second && *first <= *second;
}

} // namespace rocks
