#include "SkeletalMeshAnimationInputs.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationNodeInputs.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/IAnimationInputSource.generated.h>
#include <WorldIntegration/Components/IAnimationInputSource.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

void CollectAnimationInputs(const SkeletalMeshComponent& mesh,
                            const AnimationGraphInstance& instance,
                            AnimationNodeInputs& out) noexcept {
    if (!mesh.HasWorld() || !instance.UsesInputs()) {
        return;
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
}

} // namespace rocks
