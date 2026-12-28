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

void IAnimationInputSource::ProvideTickPrerequisites(const SkeletalMeshComponent&,
                                                     AnimationTickPrerequisites&) noexcept {
}

ObjectHandle FindParentMesh(const SkeletalMeshComponent& mesh) noexcept {
    if (!mesh.HasWorld()) {
        return {};
    }

    World& world = mesh.GetWorld();
    ObjectHandle parent = mesh.Parent();
    while (!parent.IsNull()) {
        if (world.With<SkeletalMeshComponent>(parent, [](SkeletalMeshComponent&) noexcept {})) {
            return parent;
        }

        ObjectHandle next;
        (void)world.With<SceneComponent>(
            parent, [&](SceneComponent& component) noexcept { next = component.Parent(); });
        parent = next;
    }

    return {};
}

bool CollectAnimationInputs(const SkeletalMeshComponent& mesh,
                            const AnimationGraphInstance& instance, AnimationInputStorage& storage,
                            AnimationNodeInputs& out) noexcept {
    if (!mesh.HasWorld() || !instance.UsesInputs()) {
        return false;
    }

    World& world = mesh.GetWorld();
    storage.parentMesh.mesh = FindParentMesh(mesh);
    if (world.With<SkeletalMeshComponent>(storage.parentMesh.mesh,
                                          [&](const SkeletalMeshComponent& parent) noexcept {
                                              storage.parentMesh.pose = parent.PoseView();
                                          })) {
        (void)out.Add(storage.parentMesh);
        (void)storage.waits.Add(storage.parentMesh.mesh);
    }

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
                source.Value()->ProvideTickPrerequisites(mesh, storage.waits);
            }
        }
    });
    return true;
}

} // namespace rocks
