#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/SceneComponent.h>
#include <World/WorldLog.h>

#include "MoveTeleportScope.h"

// SceneComponent의 묶은 이동 갱신 범위 기록이다(Docs/Design/PhysicsModule 11.3절 — UE
// USceneComponent::BeginScopedMovementUpdate·EndScopedMovementUpdate, FScopedMovementUpdate
// RevertMove·OnInnerScopeComplete).
namespace rocks {

namespace {

// 범위 시작과 같은 transform으로 보는 성분 허용 오차다(UE IsTransformDirty의
// FTransform::Equals(…, UE_SMALL_NUMBER)).
constexpr double ScopedTransformTolerance = math::SmallNumber<double>;

bool NearScopedVector(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= ScopedTransformTolerance &&
           math::Abs(a.y - b.y) <= ScopedTransformTolerance &&
           math::Abs(a.z - b.z) <= ScopedTransformTolerance;
}

// UE FQuat::Equals: 성분마다 허용 오차 안이면 같고, 부호가 반대인 같은 회전도 같다.
bool NearScopedRotation(const Quatd& a, const Quatd& b) noexcept {
    auto near = [](const Quatd& p, const Quatd& q, double sign) noexcept {
        return math::Abs(p.x - sign * q.x) <= ScopedTransformTolerance &&
               math::Abs(p.y - sign * q.y) <= ScopedTransformTolerance &&
               math::Abs(p.z - sign * q.z) <= ScopedTransformTolerance &&
               math::Abs(p.w - sign * q.w) <= ScopedTransformTolerance;
    };
    return near(a, b, 1.0) || near(a, b, -1.0);
}

// 큰 쪽 이동 방식이다(None < TeleportPhysics < ResetPhysics — UE SetHasTeleported).
TeleportMode LargerScopedTeleport(TeleportMode a, TeleportMode b) noexcept {
    return static_cast<uint8>(a) >= static_cast<uint8>(b) ? a : b;
}

// 안쪽 범위를 바깥 범위에 합친다(UE OnInnerScopeComplete): 안쪽이 움직였으면 움직임·이동 방식을
// 올린다. 겹침·hit 목록은 컴포넌트 하나에 이어 붙어 있어 옮길 것이 없다.
void MergeInnerScopedMovement(ScopedMovementRecord& outer, const ScopedMovementRecord& inner,
                              bool innerTransformDirty) noexcept {
    if (!inner.moved && !innerTransformDirty) {
        return;
    }

    outer.moved = true;
    outer.teleport = LargerScopedTeleport(outer.teleport, inner.teleport);
}

} // namespace

Transform SceneComponent::WorldTransformComponents() const noexcept {
    Transform world;
    world.translation = WorldLocation();
    world.rotation = WorldQuaternion();
    world.scale = WorldScale3D();
    return world;
}

bool SceneComponent::WorldTransformDiffers(const Transform& initial) const noexcept {
    const Transform now = WorldTransformComponents();
    return !NearScopedVector(now.translation, initial.translation) ||
           !NearScopedRotation(now.rotation, initial.rotation) ||
           !NearScopedVector(now.scale, initial.scale);
}

void SceneComponent::BodyReferencePose(Vec3d& location, Quatd& rotation) const noexcept {
    location = bodyReferenceLocation_;
    rotation = bodyReferenceRotation_;
}

void SceneComponent::RecordBodyReferencePose() noexcept {
    bodyReferenceLocation_ = WorldLocation();
    bodyReferenceRotation_ = WorldQuaternion();
}

bool SceneComponent::ScopedMovementMatches(usize depth, uint64 serial) const noexcept {
    return depth != 0 && depth <= scopedMovements_.Size() &&
           scopedMovements_[depth - 1].serial == serial;
}

void SceneComponent::MarkScopedMovementMoved() noexcept {
    if (IsDeferringMovementUpdates()) {
        scopedMovements_[scopedMovements_.Size() - 1].moved = true;
    }
}

void SceneComponent::RecordScopedMovementTeleport() noexcept {
    if (IsDeferringMovementUpdates()) {
        ScopedMovementRecord& record = scopedMovements_[scopedMovements_.Size() - 1];
        record.teleport = LargerScopedTeleport(record.teleport, detail::t_moveTeleport);
    }
}

usize SceneComponent::BeginScopedMovement(uint64& serial) noexcept {
    serial = 0;
    ScopedMovementRecord record;
    record.initialWorld = WorldTransformComponents();
    record.serial = scopedMovementSerial_ + 1;
    ScopedMovementListSizes(record.overlapMark, record.hitMark);
    if (!scopedMovements_.TryPushBack(record)) {
        Log::Error(LogWorld,
                   "Scene component #{Slot} could not record a scoped movement update; its "
                   "movement updates are applied immediately ({Code})",
                   Handle().slot, DiagScopedMovementContract);
        return 0;
    }

    scopedMovementSerial_ = record.serial;
    serial = record.serial;
    return scopedMovements_.Size();
}

void SceneComponent::EndScopedMovement(usize depth, uint64 serial) noexcept {
    // 파괴가 비웠으면(그 뒤 같은 깊이에 새 범위가 열렸어도) 끝낼 것이 없다(UE "Special case when
    // shutting down" — SC:1257).
    if (!ScopedMovementMatches(depth, serial)) {
        return;
    }

    // 파괴 대기면 이 범위 몫을 버린다(UE IsValid(Owner) 거짓 — 끝 처리 없음).
    if (GetState() == ComponentState::PendingDestroy) {
        const ScopedMovementRecord& first = scopedMovements_[depth - 1];
        TruncateScopedMovementLists(first.overlapMark, first.hitMark);
        (void)scopedMovements_.TryResize(depth - 1);
        return;
    }

    // 안쪽 범위가 끝나지 못했으면(소멸자가 컴포넌트를 빌리지 못함) 계약 위반이다. 안쪽 기록을 이
    // 범위에 합치고 계속한다(UE checkSlow(CurrentScopedUpdate == &CompletedScope)).
    if (scopedMovements_.Size() > depth) {
        Log::Error(LogWorld,
                   "Scoped movement update on scene component #{Slot} ended out of order (depth "
                   "{Depth} of {Open}); the inner scopes are merged into it ({Code})",
                   Handle().slot, depth, scopedMovements_.Size(), DiagScopedMovementContract);
        while (scopedMovements_.Size() > depth) {
            const ScopedMovementRecord inner = scopedMovements_[scopedMovements_.Size() - 1];
            (void)scopedMovements_.TryResize(scopedMovements_.Size() - 1);
            MergeInnerScopedMovement(scopedMovements_[scopedMovements_.Size() - 1], inner,
                                     WorldTransformDiffers(inner.initialWorld));
        }
    }

    // 끝 처리 전에 기록을 꺼낸다(UE SC:1264 — 끝 처리의 갱신이 다시 미뤄지지 않고, 알림이 새 가장
    // 바깥 범위를 열 수 있다).
    const ScopedMovementRecord record = scopedMovements_[depth - 1];
    (void)scopedMovements_.TryResize(depth - 1);
    if (!scopedMovements_.IsEmpty()) {
        MergeInnerScopedMovement(scopedMovements_[scopedMovements_.Size() - 1], record,
                                 WorldTransformDiffers(record.initialWorld));
        return;
    }

    CompleteScopedMovement(record);
}

void SceneComponent::CompleteScopedMovement(const ScopedMovementRecord& record) noexcept {
    // UE EndScopedMovementUpdate(SC:1288-1330): 바뀌었으면 범위 이동 방식으로 전파, 바뀌었거나
    // 움직였으면(갔다가 돌아와도 지나며 겹친 것은 갱신) overlap 갱신이다.
    if (PropagateScopedMovement(record)) {
        UpdateOverlaps();
    }
}

bool SceneComponent::PropagateScopedMovement(const ScopedMovementRecord& record) noexcept {
    const bool changed = WorldTransformDiffers(record.initialWorld);
    if (changed) {
        detail::MoveTeleportScope teleport(record.teleport);
        PropagateTransformUpdated();
    }

    return changed || record.moved;
}

bool SceneComponent::ScopedMovementHasMoved(usize depth, uint64 serial) const noexcept {
    return ScopedMovementMatches(depth, serial) && scopedMovements_[depth - 1].moved;
}

TeleportMode SceneComponent::ScopedMovementTeleport(usize depth, uint64 serial) const noexcept {
    return ScopedMovementMatches(depth, serial) ? scopedMovements_[depth - 1].teleport
                                                : TeleportMode::None;
}

void SceneComponent::RevertScopedMovement(usize depth, uint64 serial, const Transform& relative,
                                          ObjectHandle parent,
                                          const Transform& initialWorld) noexcept {
    if (depth != 0) {
        // 파괴가 비웠으면(그 뒤 같은 깊이에 새 범위가 열렸어도) 되돌릴 것이 없다.
        if (!ScopedMovementMatches(depth, serial)) {
            return;
        }

        // 목록을 컴포넌트가 가지므로 바깥 범위가 자르면 안쪽 몫까지 사라진다(11.3.6절).
        if (scopedMovements_.Size() != depth) {
            Log::Error(LogWorld,
                       "RevertMove on scene component #{Slot} was called on an outer scoped "
                       "movement update (depth {Depth} of {Open}) while an inner scope is "
                       "active; nothing was reverted ({Code})",
                       Handle().slot, depth, scopedMovements_.Size(), DiagScopedMovementContract);
            return;
        }
    }

    // setter로 되돌린다: 미루는 중이면 통지가 미뤄지고 overlap 갱신은 움직임 표시가 된다(아래에서
    // 지운다), Immediate면 전파·overlap 갱신이 바로 된다(UE RevertMove).
    if (WorldTransformDiffers(initialWorld)) {
        if (parent_ != parent) {
            Log::Warning(LogWorld,
                         "RevertMove on scene component #{Slot} restores the relative transform "
                         "under a different attach parent than at the start of the scope; the "
                         "world location differs from the start ({Code})",
                         Handle().slot, DiagScopedRevertReparented);
        }

        if (auto restored = SetRelativeTransform(relative); !restored) {
            Log::Error(LogWorld,
                       "RevertMove on scene component #{Slot} could not restore the relative "
                       "transform ({Error}; {Code})",
                       Handle().slot, restored.Error(), DiagScopedMovementContract);
        }
    }

    if (depth != 0) {
        ScopedMovementRecord& record = scopedMovements_[depth - 1];
        record.moved = false;
        record.teleport = TeleportMode::None;
        TruncateScopedMovementLists(record.overlapMark, record.hitMark);
    }
}

} // namespace rocks
