#include "MotionWarpTargetEdges.h"

#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/ComponentMovers.h>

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

} // namespace motion_warp_target_edges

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

    if (auto collected = CollectComponentMovers(world, root, after_); !collected) {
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
            if (auto collected = CollectComponentMovers(world, scene, before_); !collected) {
                return collected;
            }
        }

        for (const ObjectHandle before : before_) {
            for (const ObjectHandle after : after_) {
                const Edge edge{after, before};
                if (before == after || motion_warp_target_edges::Contains(wanted_, edge) ||
                    !CanTickBefore(world, before, after)) {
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
