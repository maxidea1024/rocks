#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/ActorPlacement.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

#include "EnginePlacementScope.h"
#include "MoveTeleportScope.h"

// 배치의 표시와 서버에서 받은 배치다(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6d장).
namespace rocks {
namespace {

// child 먼저, parent 나중에 적용하는 변환의 성분별 합성이다. 축에 맞지 않은 크기의 일그러짐은
// 버린다.
Transform ComposeByParts(const Transform& child, const Transform& parent) noexcept {
    Transform world;
    world.rotation = parent.rotation * child.rotation;
    world.scale = child.scale * parent.scale;
    world.translation =
        parent.rotation.RotateVector(parent.scale * child.translation) + parent.translation;
    return world;
}

Transform ComposeExactly(const Transform& child, const Mat4d& parent,
                         const Transform& parentParts) noexcept {
    auto exact = Transform::TryFromMatrix(child.ToMatrix() * parent);
    return exact ? exact.Value() : ComposeByParts(child, parentParts);
}

} // namespace

Transform SceneComponent::AttachedTransform() const noexcept {
    if (!anchored_ || !HasWorld()) {
        return relative_;
    }

    const ComponentAnchorFrame* frame = GetWorld().FindComponentAnchorFrame(Handle());
    const Transform anchor = AnchorTransform();
    const Mat4d matrix = frame != nullptr ? frame->matrix * anchor.ToMatrix() : anchor.ToMatrix();
    Transform placed =
        ComposeExactly(relative_, matrix, ComposeByParts(AnchorFrameComponents(), anchor));
    placed.translation = absoluteLocation_ ? relative_.translation : placed.translation;
    placed.rotation = absoluteRotation_ ? relative_.rotation : placed.rotation;
    placed.scale = absoluteScale_ ? relative_.scale : placed.scale;
    return placed;
}

Transform
SceneComponent::WorldTransformOfAttached(const ReceivedPlacement& placement) const noexcept {
    auto local = GetSocketTransform(placement.socket, TransformSpace::Component);
    const Transform socket = local ? local.Value() : Transform::Identity();
    Transform world = ComposeExactly(placement.transform, socket.ToMatrix() * WorldMatrix(),
                                     ComposeByParts(socket, WorldTransformOrComponents()));
    world.translation =
        placement.absoluteLocation ? placement.transform.translation : world.translation;
    world.rotation = placement.absoluteRotation ? placement.transform.rotation : world.rotation;
    world.scale = placement.absoluteScale ? placement.transform.scale : world.scale;
    return world;
}

void SceneComponent::OnPlacementMarked(bool fromParent) noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const bool teleported = detail::t_moveTeleport != TeleportMode::None;
    if (placementTracking_ == ActorTransformTracking::WithParent ||
        (placementTracking_ == ActorTransformTracking::Own && !fromParent)) {
        world.MarkActorMoved(MovedActor{.actor = GetOwner(),
                                        .teleported = teleported,
                                        .ownMoved = !fromParent,
                                        .ownTeleported = teleported && !fromParent});
    }

    if (TransformTracking() == ComponentTransformTracking::WithParent ||
        (TransformTracking() == ComponentTransformTracking::Own && !fromParent)) {
        world.MarkComponentMoved(MovedComponent{.component = Handle(), .teleported = teleported});
    }

#if !ROCKS_BUILD_RELEASE
    // 끝내기 전에는 만드는 코드가 자리를 정한다. 받은 자리는 그 뒤에 온다.
    if (IsMovedByServer() && !fromParent && !placedByEngine_ && IsPastGameInitialization()) {
        world.ReportLocalMove(GetOwner(), rootMovedByServer_ ? ObjectHandle{} : Handle());
    }
#endif
}

void SceneComponent::MarkOwnerMoved() noexcept {
    if (placementTracking_ != ActorTransformTracking::None && HasWorld()) {
        GetWorld().MarkActorMoved(MovedActor{.actor = GetOwner(), .ownMoved = true});
    }
}

void SceneComponent::MarkRelinked() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (placementTracking_ != ActorTransformTracking::None) {
        GetWorld().MarkActorMoved(GetOwner());
    }

    if (TransformTracking() >= ComponentTransformTracking::Own) {
        GetWorld().MarkComponentMoved(Handle());
    }
}

void SceneComponent::SetMovedByServer(bool& reason, bool moved) noexcept {
    if (reason == moved) {
        return;
    }

    reason = moved;
    OnMovedByServerChanged();
}

Result<void> SceneComponent::SetReplicateTransform(bool replicated) noexcept {
    if (auto allowed = CheckReplicationChange(); !allowed) {
        return allowed;
    }

    return AssignReplicateTransform(replicated);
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
    MarkRelinked();
    world.MarkAttachedMoved(self);
    NoteParentChanged();
}

void SceneComponent::NoteParentChanged() noexcept {
    const ObjectHandle owner = GetOwner();
    World& world = GetWorld();
    if (world.RootOf(owner) == Handle()) {
        world.NoticeAnnouncedActor(ActorNoticeKind::AttachmentChanged, owner, ObjectHandle{});
    }
}

void SceneComponent::LeaveDestroyedParent(ObjectHandle newParent) noexcept {
    if (!HasWorld() || parent_.IsNull()) {
        return;
    }

    const detail::EnginePlacementScope placing(placedByEngine_);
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

    const detail::EnginePlacementScope placing(placedByEngine_);
    const detail::MoveTeleportScope teleport(placement.teleport ? TeleportMode::TeleportPhysics
                                                                : TeleportMode::None);
    const bool held = IsMovedByServer();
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
        if (flagged) {
            MarkRelinked();
            GetWorld().MarkAttachedMoved(Handle());
        }

        WritePlacement(placement.transform);
    }

    // 통지를 받은 코드가 이미 다른 데로 옮겼으면 그대로 둔다.
    if (parent_ == placement.parent) {
        if (relinked && !parent_.IsNull()) {
            OnAttachedToParent(AttachmentRules::KeepRelativeTransform());
        }

        // 통지를 받은 코드가 놓았으면 용접은 이제 이쪽 설정이 정한다.
        if (parent_ == placement.parent && held == IsMovedByServer()) {
            ApplyReceivedWeld(placement.welded);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
