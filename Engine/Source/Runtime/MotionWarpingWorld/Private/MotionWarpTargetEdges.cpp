#include "MotionWarpTargetEdges.h"

#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks::detail {

namespace motion_warp_target_edges {

template <class T>
bool Contains(const Array<T>& values, const T& value) noexcept {
    for (const T& existing : values) {
        if (existing == value) {
            return true;
        }
    }

    return false;
}

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    const auto owner = world.With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

ObjectHandle ParentOf(World& world, ObjectHandle scene) noexcept {
    const auto parent = world.With<SceneComponent>(
        scene, [](const SceneComponent& value) noexcept { return value.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

// component의 OnTick이 도는 단계다. 돌지 않으면 비어 있다.
Optional<TickPhase> PhaseOf(World& world, ObjectHandle component) noexcept {
    Optional<TickPhase> phase;
    (void)world.With<Component>(component, [&](const Component& value) noexcept {
        if (value.GetTickSettings().tick) {
            phase = value.GetTickSettings().phase;
        }
    });
    return phase;
}

// 뒤의 단계에 있는 것을 먼저 돌게 하면 after가 그 단계로 밀린다.
bool CanOrder(World& world, ObjectHandle before, ObjectHandle after) noexcept {
    const Optional<TickPhase> first = PhaseOf(world, before);
    const Optional<TickPhase> second = PhaseOf(world, after);
    return first && second && *first <= *second;
}

} // namespace motion_warp_target_edges

Result<void> CollectMotionWarpMovers(World& world, ObjectHandle scene,
                                     Array<ObjectHandle>& out) noexcept {
    const ObjectHandle owner = motion_warp_target_edges::OwnerOf(world, scene);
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

Result<void> MotionWarpTargetEdges::CollectWanted(World& world, ObjectHandle actor,
                                                  Span<const MotionWarpTarget> targets) noexcept {
    wanted_.Clear();
    after_.Clear();
    ObjectHandle root;
    (void)world.With<Actor>(actor,
                            [&](const Actor& value) noexcept { root = value.RootComponent(); });
    if (root.IsNull()) {
        return Result<void>::Success();
    }

    if (auto collected = CollectMotionWarpMovers(world, root, after_); !collected) {
        return collected;
    }

    for (const MotionWarpTarget& target : targets) {
        const ObjectHandle component = target.component.Handle();
        // 자기 Actor의 순서는 이동과 메시가 정한다.
        if (!target.follows || component.IsNull() ||
            motion_warp_target_edges::OwnerOf(world, component) == actor) {
            continue;
        }

        before_.Clear();
        // 본의 자리는 메시가 pose를 계산해야 바뀐다.
        if (!target.bone.IsNone()) {
            if (auto added = before_.TryPushBack(component); !added) {
                return added;
            }
        }

        // 자기 Actor에 붙어 있는 목표는 이 Actor와 함께 움직이므로 거기서 멈춘다.
        for (ObjectHandle scene = component;
             !scene.IsNull() && motion_warp_target_edges::OwnerOf(world, scene) != actor;
             scene = motion_warp_target_edges::ParentOf(world, scene)) {
            if (auto collected = CollectMotionWarpMovers(world, scene, before_); !collected) {
                return collected;
            }
        }

        for (const ObjectHandle before : before_) {
            for (const ObjectHandle after : after_) {
                const Edge edge{after, before};
                if (before == after || motion_warp_target_edges::Contains(wanted_, edge) ||
                    !motion_warp_target_edges::CanOrder(world, before, after)) {
                    continue;
                }

                if (auto added = wanted_.TryPushBack(edge); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MotionWarpTargetEdges::Update(World& world, ObjectHandle actor,
                                           Span<const MotionWarpTarget> targets) noexcept {
    if (auto collected = CollectWanted(world, actor, targets); !collected) {
        return collected;
    }

    // 걸 자리를 먼저 마련해야 건 간선을 잊지 않는다.
    if (auto reserved = edges_.TryReserve(edges_.Size() + wanted_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = edges_.Size(); index > 0; --index) {
        const Edge edge = edges_[index - 1];
        if (!motion_warp_target_edges::Contains(wanted_, edge)) {
            (void)world.RemoveTickPrerequisite({edge.after}, {edge.before}, TickEdgeSource::Target);
            (void)edges_.TryRemoveAtSwap(index - 1);
        }
    }

    for (const Edge& edge : wanted_) {
        if (!motion_warp_target_edges::Contains(edges_, edge) &&
            world.AddTickPrerequisite({edge.after}, {edge.before}, TickEdgeSource::Target)) {
            (void)edges_.TryPushBack(edge);
        }
    }

    return Result<void>::Success();
}

void MotionWarpTargetEdges::Clear(World& world) noexcept {
    for (const Edge& edge : edges_) {
        (void)world.RemoveTickPrerequisite({edge.after}, {edge.before}, TickEdgeSource::Target);
    }

    edges_.Clear();
}

} // namespace rocks::detail
