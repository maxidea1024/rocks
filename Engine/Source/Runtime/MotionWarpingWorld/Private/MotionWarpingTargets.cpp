#include "MotionWarpingLog.h"
#include "MotionWarpingState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 목표를 담고 그 자리를 읽는다(Docs/Design/MotionWarping 2.2절).
namespace rocks {

namespace motion_warping_targets {

// 목표와 주인의 수평 거리가 이보다 짧으면(cm) 주인을 향하는 축을 정하지 않는다.
constexpr double MinOwnerDistance = 0.01;

bool IsFinite(const MotionWarpTarget& target) noexcept {
    return target.location.IsFinite() && target.rotation.IsFinite() &&
           target.locationOffset.IsFinite() && target.rotationOffset.IsFinite();
}

// 목표에서 떨어진 위치를 재는 축이다.
Quatd OffsetAxes(MotionWarpOffsetSpace space, const Quatd& target,
                 const Quatd& towardOwner) noexcept {
    switch (space) {
    case MotionWarpOffsetSpace::Target:
        return target;
    case MotionWarpOffsetSpace::TowardOwner:
        return towardOwner;
    case MotionWarpOffsetSpace::World:
        break;
    }

    return Quatd::Identity();
}

} // namespace motion_warping_targets

Result<void> MotionWarpingComponent::SetTarget(const MotionWarpTarget& target) noexcept {
    if (target.name.IsNone() || !motion_warping_targets::IsFinite(target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle component = target.component.Handle();
    if (!component.IsNull() && !IsUsableComponent(component)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ensured = EnsureState(); !ensured) {
        return ensured;
    }

    const usize index = TargetIndex(target.name);
    if (index == targets_.Size()) {
        if (auto reserved = state_->targets.TryReserve(index + 1); !reserved) {
            return reserved;
        }

        if (auto added = targets_.TryPushBack(target); !added) {
            return added;
        }

        (void)state_->targets.TryPushBack(detail::MotionWarpTargetState());
    } else {
        targets_[index] = target;
        state_->targets[index] = {};
    }

    state_->targets[index].rotation = target.rotation.ToQuaternion();
    if (!component.IsNull()) {
        PlaceOwnerAxes(index);
        ReadTarget(index);
    }

    UpdateTargetEdges();
    return Result<void>::Success();
}

bool MotionWarpingComponent::IsUsableComponent(ObjectHandle component) const noexcept {
    if (!HasWorld()) {
        return false;
    }

    const auto registered =
        GetWorld().With<SceneComponent>(component, [](const SceneComponent& scene) noexcept {
            return scene.IsRegistered() && scene.GetState() != ComponentState::PendingDestroy;
        });
    return registered && registered.Value();
}

bool MotionWarpingComponent::IsFollowing(const MotionWarpTarget& target) noexcept {
    return target.follows && !target.component.Handle().IsNull();
}

Result<void> MotionWarpingComponent::SetTargetTransform(Name name, const Vec3d& location,
                                                        const Rotator<double>& rotation) noexcept {
    MotionWarpTarget target;
    target.name = name;
    target.location = location;
    target.rotation = rotation;
    return SetTarget(target);
}

Result<void> MotionWarpingComponent::SetTargetComponent(Name name,
                                                        WeakObjectRef<SceneComponent> component,
                                                        Name bone) noexcept {
    if (component.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MotionWarpTarget target;
    target.name = name;
    target.component = component;
    target.bone = bone;
    target.follows = true;
    return SetTarget(target);
}

Result<void> MotionWarpingComponent::RemoveTarget(Name name) noexcept {
    const bool isAnyRuleErased = EraseTargetRules(name);
    const usize index = TargetIndex(name);
    if (index == targets_.Size()) {
        return isAnyRuleErased ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::NotFound);
    }

    (void)targets_.TryRemoveAtSwap(index);
    (void)state_->targets.TryRemoveAtSwap(index);
    UpdateTargetEdges();
    return Result<void>::Success();
}

void MotionWarpingComponent::RemoveAllTargets() noexcept {
    targets_.Clear();
    if (state_) {
        state_->targets.Clear();
        state_->rules.Clear();
        UpdateTargetEdges();
    }
}

const MotionWarpTarget* MotionWarpingComponent::FindTarget(Name name) const noexcept {
    const usize index = TargetIndex(name);
    return index < targets_.Size() ? &targets_[index] : nullptr;
}

usize MotionWarpingComponent::TargetIndex(Name name) const noexcept {
    usize index = 0;
    while (index < targets_.Size() && targets_[index].name != name) {
        ++index;
    }

    return index;
}

void MotionWarpingComponent::PlaceOwnerAxes(usize index) noexcept {
    const MotionWarpTarget& target = targets_[index];
    if (target.offsetSpace != MotionWarpOffsetSpace::TowardOwner) {
        return;
    }

    World& world = GetWorld();
    const auto owner = world.With<Actor>(
        GetOwner(), [](const Actor& actor) noexcept { return actor.ActorLocation(); });
    const Optional<Transform> base = ReadTargetComponent(index);
    if (!owner || !base) {
        return;
    }

    const Vec3d toward = owner.Value() - base->TransformPoint(Vec3d());
    if (math::Sqrt(toward.x * toward.x + toward.y * toward.y) >
        motion_warping_targets::MinOwnerDistance) {
        // roll이 0이면 y는 위와 x에 직각이다.
        state_->targets[index].ownerAxes = Rotator<double>::FromDirection(toward).ToQuaternion();
        return;
    }

    state_->targets[index].ownerAxes = base->ToTransform3d().rotation;
    Log::Warning(LogMotionWarping,
                 "A warp target of motion warping component #{Component} uses its own axes for the "
                 "offset because its actor is right at the target",
                 Handle().slot);
}

Optional<Transform> MotionWarpingComponent::ReadTargetComponent(usize index) noexcept {
    const MotionWarpTarget& target = targets_[index];
    World& world = GetWorld();
    Optional<Transform> read;
    (void)world.With<SceneComponent>(
        target.component.Handle(), [&](const SceneComponent& scene) noexcept {
            if (!scene.IsRegistered()) {
                return;
            }

            NamePool* const names = world.Objects().Names();
            if (!target.bone.IsNone() && names != nullptr) {
                const auto bone = names->Acquire(target.bone);
                if (bone && scene.HasSocket(bone.Value().View())) {
                    if (const auto socket =
                            scene.GetSocketTransform(bone.Value().View(), TransformSpace::World)) {
                        read = socket.Value();
                        return;
                    }
                }
            }

            read = Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
            if (!target.bone.IsNone() && !state_->targets[index].warnedMissingBone) {
                state_->targets[index].warnedMissingBone = true;
                Log::Warning(LogMotionWarping,
                             "A warp target of motion warping component #{Component} uses the "
                             "location of component #{Target} because it does not have the bone or "
                             "socket",
                             Handle().slot, target.component.Handle().slot);
            }
        });
    if (read && !read->IsValid()) {
        read.Reset();
    }

    return read;
}

void MotionWarpingComponent::ReadTarget(usize index) noexcept {
    const Optional<Transform> read = ReadTargetComponent(index);
    if (!read) {
        return; // 사라진 목표는 마지막 자리에 남는다
    }

    MotionWarpTarget& target = targets_[index];
    detail::MotionWarpTargetState& state = state_->targets[index];
    const Transform3d base = read->ToTransform3d();
    const Quatd axes =
        motion_warping_targets::OffsetAxes(target.offsetSpace, base.rotation, state.ownerAxes);
    target.location = base.translation + axes.RotateVector(target.locationOffset);
    state.rotation = base.rotation * target.rotationOffset.ToQuaternion();
    if (const auto angles = Rotator<double>::TryFromQuaternion(state.rotation)) {
        target.rotation = angles.Value();
    }
}

void MotionWarpingComponent::UpdateTargetEdges() noexcept {
    if (!state_ || !IsRegistered()) {
        return;
    }

    if (auto updated = state_->edges.Update(GetWorld(), GetOwner(), targets_.View()); !updated) {
        Log::Warning(
            LogMotionWarping,
            "Motion warping component #{Component} may read moving targets one frame late: "
            "{Error}",
            Handle().slot, ErrorCodeName(updated.Error()));
    }
}

uint32 MotionWarpingComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    uint32 changed = Component::RemapRegenerationHandles(remap, user);
    for (MotionWarpTarget& target : targets_) {
        ObjectHandle component = target.component.Handle();
        if (RemapRegenerationHandle(component, remap, user) != 0) {
            target.component = WeakObjectRef<SceneComponent>(component);
            ++changed;
        }
    }

    if (state_) {
        for (detail::MotionWarpTargetRule& rule : state_->rules) {
            for (MotionWarpCondition& condition : rule.conditions) {
                ObjectHandle component = condition.component.Handle();
                if (RemapRegenerationHandle(component, remap, user) != 0) {
                    condition.component = WeakObjectRef<SceneComponent>(component);
                    ++changed;
                }
            }
        }
    }

    UpdateTargetEdges();
    return changed;
}

} // namespace rocks
