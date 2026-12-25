#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/ActorPlacement.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

#include "MoveTeleportScope.h"

// 배치의 표시와 서버에서 받은 배치다(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6d장).
namespace rocks {

namespace {

// 엔진이 서버의 뜻대로 옮기는 동안 세운다. 게임 코드가 옮긴 것으로 치지 않는다.
class EnginePlacementScope {
public:
    explicit EnginePlacementScope(bool& flag) noexcept : flag_(flag), previous_(flag) {
        flag_ = true;
    }

    ~EnginePlacementScope() {
        flag_ = previous_;
    }

    EnginePlacementScope(const EnginePlacementScope&) = delete;
    EnginePlacementScope& operator=(const EnginePlacementScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

} // namespace

void SceneComponent::OnPlacementMarked(bool fromParent) noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (placementTracking_ == ActorTransformTracking::WithParent ||
        (placementTracking_ == ActorTransformTracking::Own && !fromParent)) {
        world.MarkActorMoved(GetOwner(), detail::t_moveTeleport != TeleportMode::None);
    }

#if !ROCKS_BUILD_RELEASE
    // 끝내기 전에는 만드는 코드가 자리를 정한다. 받은 자리는 그 뒤에 온다.
    if (movedByServer_ && !fromParent && !placedByEngine_ && IsPastGameInitialization()) {
        world.ReportLocalMove(GetOwner());
    }
#endif
}

void SceneComponent::MarkOwnerMoved() noexcept {
    if (placementTracking_ != ActorTransformTracking::None && HasWorld()) {
        GetWorld().MarkActorMoved(GetOwner());
    }
}

void SceneComponent::SetMovedByServer(bool moved) noexcept {
    if (movedByServer_ == moved) {
        return;
    }

    movedByServer_ = moved;
    OnMovedByServerChanged();
}

void SceneComponent::UnlinkParent() noexcept {
    OnDetachingFromParent();
    const ObjectHandle self = Handle();
    World& world = GetWorld();
    (void)world.With<SceneComponent>(
        parent_, [self](SceneComponent& component) noexcept { component.RemoveChild(self); });
    world.UpdateAttachmentTicks(self, parent_, {});
    parent_ = {};
    attachParent_ = {};
    attachSocket_.Clear();
}

void SceneComponent::LeaveDestroyedParent(ObjectHandle newParent) noexcept {
    if (!HasWorld() || parent_.IsNull()) {
        return;
    }

    const EnginePlacementScope placing(placedByEngine_);
    const Transform current = WorldTransformOrComponents();
    const AttachmentRules rules = AttachmentRules::KeepWorldTransform();
    World& world = GetWorld();
    if (!newParent.IsNull()) {
        auto target = world.With<SceneComponent>(newParent, [](SceneComponent& component) noexcept {
            return component.GetSocketTransform(StringView(), TransformSpace::World);
        });
        auto relative = target ? KeepWorldRelative(current, target.Value(), rules)
                               : Result<Transform>::Failure(target.Error());
        if (relative && relative.Value().IsValid() && LinkParent(newParent, StringView())) {
            WritePlacement(relative.Value());
            OnAttachedToParent(rules);
            return;
        }
    }

    UnlinkParent();
    WritePlacement(current);
}

void SceneComponent::DetachInPlace() noexcept {
    LeaveDestroyedParent({});
}

void SceneComponent::WritePlacement(const Transform& relative) noexcept {
    DropAnchor();
    relative_ = relative;
    worldDirty_ = false;
    MarkDirty();
    NotifyTransformUpdated();
}

Result<void> SceneComponent::ApplyReceivedPlacement(const ReceivedPlacement& placement) noexcept {
    if (!HasWorld() || !placement.transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const EnginePlacementScope placing(placedByEngine_);
    const detail::MoveTeleportScope teleport(placement.teleport ? TeleportMode::TeleportPhysics
                                                                : TeleportMode::None);
    const bool relinked = placement.parent != parent_ ||
                          (!parent_.IsNull() && placement.socket != attachSocket_.View());
    if (relinked) {
        if (placement.parent.IsNull()) {
            UnlinkParent();
        } else if (auto linked = LinkParent(placement.parent, placement.socket); !linked) {
            return linked;
        }
    }

    const bool flagged = placement.absoluteLocation != absoluteLocation_ ||
                         placement.absoluteRotation != absoluteRotation_ ||
                         placement.absoluteScale != absoluteScale_;
    if (relinked || flagged || anchored_ ||
        !detail::ValueSame<Transform>::Same(relative_, placement.transform)) {
        absoluteLocation_ = placement.absoluteLocation;
        absoluteRotation_ = placement.absoluteRotation;
        absoluteScale_ = placement.absoluteScale;
        WritePlacement(placement.transform);
    }

    // 통지를 받은 코드가 이미 다른 데로 옮겼으면 그대로 둔다.
    if (parent_ == placement.parent) {
        if (relinked && !parent_.IsNull()) {
            OnAttachedToParent(AttachmentRules::KeepRelativeTransform());
        }

        ApplyReceivedWeld(placement.welded);
    }

    return Result<void>::Success();
}

} // namespace rocks
