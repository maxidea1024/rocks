#include <Core/Assert.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Movement/IRootMotionModifier.generated.h>
#include <World/Movement/IRootMotionModifier.h>
#include <World/Movement/IRootMotionProvider.generated.h>
#include <World/Movement/IRootMotionProvider.h>
#include <World/Movement/RootMotionMove.h>
#include <World/World.h>

namespace rocks {

namespace root_motion_move {

// component가 살아 있는 Interface면 function을 부르고 참이다.
template <class Interface, class Function>
bool WithInterface(World& world, ObjectHandle component, Function&& function) noexcept {
    if (component.IsNull()) {
        return false;
    }

    auto state = world.GetComponentState(component);
    if (!state || state.Value() == ComponentState::PendingDestroy) {
        return false;
    }

    ObjectAccessScope scope(world.Access());
    auto borrow = world.Resolve<Object>(component);
    if (!borrow) {
        return false;
    }

    auto value = ObjectCast<Interface>(borrow.Value());
    if (!value || value.Value() == nullptr) {
        return false;
    }

    function(*value.Value());
    return true;
}

// 목록에서 가장 앞의 등록되고 켜진 IRootMotionModifier다. 없으면 null이다.
ObjectHandle FindModifier(World& world, ObjectHandle actor) noexcept {
    ObjectHandle found;
    (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
        for (const ObjectHandle component : owner.Components()) {
            bool isWorking = false;
            (void)world.With<Component>(component, [&](const Component& value) noexcept {
                isWorking = value.IsRegistered() && value.IsEnabled();
            });
            if (isWorking && WithInterface<IRootMotionModifier>(
                                 world, component, [](const IRootMotionModifier&) noexcept {})) {
                found = component;
                return;
            }
        }
    });
    return found;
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
            (void)root_motion_move::WithInterface<IRootMotionProvider>(
                world, component, [&](const IRootMotionProvider& provider) noexcept {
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
    (void)root_motion_move::WithInterface<IRootMotionProvider>(
        world, provider, [&](IRootMotionProvider& value) noexcept {
            motion = value.AdvanceRootMotion(deltaSeconds);
        });
    return motion;
}

Transform3f ModifyRootMotion(World& world, ObjectHandle actor,
                             const RootMotionModifierContext& context,
                             const Transform3f& motion) noexcept {
    Transform3f modified = motion;
    // Actor를 빌린 채로 게임의 처리기를 부르지 않도록 먼저 찾는다.
    const ObjectHandle modifier = root_motion_move::FindModifier(world, actor);
    const bool isModified = root_motion_move::WithInterface<IRootMotionModifier>(
        world, modifier, [&](IRootMotionModifier& value) noexcept {
            modified = value.ModifyRootMotion(context, motion);
            ROCKS_ASSERT(modified.IsValid());
        });
    if (!isModified) {
        modified.translation = motion.translation * static_cast<float>(context.translationScale);
    }

    return modified;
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
