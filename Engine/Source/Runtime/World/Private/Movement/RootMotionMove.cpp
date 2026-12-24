#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Movement/IRootMotionProvider.generated.h>
#include <World/Movement/IRootMotionProvider.h>
#include <World/Movement/RootMotionMove.h>
#include <World/World.h>

namespace rocks {

namespace root_motion_move {

// component가 살아 있는 IRootMotionProvider면 function을 부른다.
template <class Function>
void WithProvider(World& world, ObjectHandle component, Function&& function) noexcept {
    if (component.IsNull()) {
        return;
    }

    auto state = world.GetComponentState(component);
    if (!state || state.Value() == ComponentState::PendingDestroy) {
        return;
    }

    ObjectAccessScope scope(world.Access());
    auto borrow = world.Resolve<Object>(component);
    if (!borrow) {
        return;
    }

    auto provider = ObjectCast<IRootMotionProvider>(borrow.Value());
    if (provider && provider.Value() != nullptr) {
        function(*provider.Value());
    }
}

} // namespace root_motion_move

ObjectHandle FindRootMotionProvider(World& world, ObjectHandle actor,
                                    ObjectHandle before) noexcept {
    ObjectHandle found;
    (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
        for (const ObjectHandle component : owner.Components()) {
            if (component == before && !before.IsNull()) {
                return;
            }

            bool isPlaying = false;
            root_motion_move::WithProvider(world, component,
                                           [&](const IRootMotionProvider& provider) noexcept {
                                               isPlaying = provider.IsPlayingRootMotion();
                                           });
            if (isPlaying) {
                found = component;
                return;
            }
        }
    });
    return found;
}

Optional<Transform3f> AdvanceRootMotion(World& world, ObjectHandle provider,
                                        double deltaSeconds) noexcept {
    Optional<Transform3f> motion;
    root_motion_move::WithProvider(world, provider, [&](IRootMotionProvider& value) noexcept {
        motion = value.AdvanceRootMotion(deltaSeconds);
    });
    return motion;
}

RootMotionMove ConvertRootMotionToWorld(const Transform& component, const Transform& actor,
                                        const Transform3f& motion) noexcept {
    // UE USkeletalMeshComponent::ConvertLocalRootMotionToWorld.
    const Transform3d componentToWorld = component.ToTransform3d();
    const Transform3d actorToWorld = actor.ToTransform3d();
    const Transform3d actorToComponent = actorToWorld.RelativeToDiscardShear(componentToWorld);
    const Transform3d movedComponent =
        Transform3d::MultiplyDiscardShear(motion.ToTransform3d(), componentToWorld);
    const Transform3d movedActor =
        Transform3d::MultiplyDiscardShear(actorToComponent, movedComponent);
    RootMotionMove move;
    move.translation = movedActor.translation - actorToWorld.translation;
    const Quatd turned = componentToWorld.rotation * motion.ToTransform3d().rotation;
    const auto rotation = (turned * componentToWorld.rotation.Conjugate()).TryNormalize();
    move.rotation = rotation ? rotation.Value() : Quatd::Identity();
    return move;
}

} // namespace rocks
