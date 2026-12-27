#include "SkeletalMeshAnimationInputs.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationNodeInputs.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/IAnimationInputSource.generated.h>
#include <WorldIntegration/Components/IAnimationInputSource.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ParentMeshPoseInput)

namespace rocks {

namespace {

// 붙어 있는 가장 가까운 스켈레탈 메시의 자세를 out에 담는다. 없으면 거짓이다.
bool FindParentMeshPose(const SkeletalMeshComponent& mesh, ParentMeshPoseInput& out) noexcept {
    World& world = mesh.GetWorld();
    ObjectHandle parent = mesh.Parent();
    while (!parent.IsNull()) {
        const auto found = world.With<SkeletalMeshComponent>(
            parent, [&](SkeletalMeshComponent& component) noexcept {
                out.mesh = parent;
                out.pose = component.PoseView();
            });
        if (found) {
            return true;
        }

        ObjectHandle next;
        (void)world.With<SceneComponent>(
            parent, [&](SceneComponent& component) noexcept { next = component.Parent(); });
        parent = next;
    }

    return false;
}

} // namespace

bool CollectAnimationInputs(const SkeletalMeshComponent& mesh,
                            const AnimationGraphInstance& instance, AnimationInputStorage& storage,
                            AnimationNodeInputs& out) noexcept {
    if (!mesh.HasWorld() || !instance.UsesInputs()) {
        return false;
    }

    if (FindParentMeshPose(mesh, storage.parentMesh)) {
        (void)out.Add(storage.parentMesh);
    }

    World& world = mesh.GetWorld();
    (void)world.With<Actor>(mesh.GetOwner(), [&](Actor& owner) noexcept {
        ObjectAccessScope scope(world.Access());
        for (const ObjectHandle component : owner.Components()) {
            const auto state = world.GetComponentState(component);
            if (!state || state.Value() == ComponentState::PendingDestroy) {
                continue;
            }

            auto borrow = world.Resolve<Object>(component);
            if (!borrow) {
                continue;
            }

            auto source = ObjectCast<IAnimationInputSource>(borrow.Value());
            if (source && source.Value() != nullptr) {
                source.Value()->ProvideAnimationInputs(mesh, out);
            }
        }
    });
    return true;
}

} // namespace rocks
