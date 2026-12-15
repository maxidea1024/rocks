#include <Core/Diagnostics/Log.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/ScopedMovementUpdate.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 묶은 이동 갱신 범위다(Docs/Design/PhysicsModule 11.3절 — UE FScopedMovementUpdate). 범위 기록은
// SceneComponent가 갖고(11.3.2절) 이 객체는 handle·깊이·시작 transform만 갖는다.
namespace rocks {

namespace {

// 컴포넌트를 다시 빌리지 못한 이유를 남긴다. 없는 객체(옛 세대)는 UE IsValid 거짓처럼 조용히
// 넘어간다.
void ReportScopedBorrowFailure(ObjectHandle component, ErrorCode error,
                               const char* action) noexcept {
    if (error == ErrorCode::StaleHandle) {
        return;
    }

    Log::Error(LogWorld,
               "Scoped movement update could not borrow scene component #{Slot} to {Action} "
               "({Error}; {Code})",
               component.slot, StringView(action), error, DiagScopedMovementContract);
}

} // namespace

ScopedMovementUpdate::ScopedMovementUpdate(World& world, ObjectHandle component,
                                           ScopedUpdateMode mode) noexcept
    : world_(&world) {
    if (component.IsNull()) {
        return;
    }

    auto begun = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        initialRelative_ = scene.RelativeTransform();
        initialWorld_ = scene.WorldTransformComponents();
        initialParent_ = scene.Parent();
        bool deferred = mode == ScopedUpdateMode::Deferred;
        // 미루는 범위 안의 Immediate는 Deferred다(UE ScopedMovementUpdate.cpp:25-35).
        if (!deferred && scene.IsDeferringMovementUpdates()) {
            Log::Error(LogWorld,
                       "Immediate scoped movement update on scene component #{Slot} was opened "
                       "inside a deferred scope; it defers its updates instead ({Code})",
                       component.slot, DiagScopedMovementContract);
            deferred = true;
        }

        if (deferred) {
            depth_ = scene.BeginScopedMovement(serial_);
        }
    });
    if (!begun) {
        if (begun.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogWorld,
                       "Scoped movement update target #{Slot} is not a scene component; the "
                       "scope does nothing ({Code})",
                       component.slot, DiagScopedMovementContract);
        } else {
            ReportScopedBorrowFailure(component, begun.Error(), "begin the scope");
        }

        return;
    }

    component_ = component;
}

ScopedMovementUpdate::~ScopedMovementUpdate() {
    if (depth_ == 0) {
        return;
    }

    const usize depth = depth_;
    const uint64 serial = serial_;
    auto ended =
        world_->With<SceneComponent>(component_, [depth, serial](SceneComponent& scene) noexcept {
            scene.EndScopedMovement(depth, serial);
        });
    if (!ended) {
        ReportScopedBorrowFailure(component_, ended.Error(), "end the scope");
    }
}

void ScopedMovementUpdate::RevertMove() noexcept {
    if (component_.IsNull()) {
        return;
    }

    auto reverted =
        world_->With<SceneComponent>(component_, [this](SceneComponent& scene) noexcept {
            scene.RevertScopedMovement(depth_, serial_, initialRelative_, initialParent_,
                                       initialWorld_);
        });
    if (!reverted) {
        ReportScopedBorrowFailure(component_, reverted.Error(), "revert the move");
    }
}

bool ScopedMovementUpdate::HasMoved(bool testTransform) const noexcept {
    if (component_.IsNull()) {
        return false;
    }

    auto moved = world_->With<SceneComponent>(component_, [&](SceneComponent& scene) noexcept {
        return scene.ScopedMovementHasMoved(depth_, serial_) ||
               (testTransform && scene.WorldTransformDiffers(initialWorld_));
    });
    if (!moved) {
        ReportScopedBorrowFailure(component_, moved.Error(), "test movement");
        return false;
    }

    return moved.Value();
}

bool ScopedMovementUpdate::IsTransformDirty() const noexcept {
    if (component_.IsNull()) {
        return false;
    }

    auto dirty = world_->With<SceneComponent>(component_, [this](SceneComponent& scene) noexcept {
        return scene.WorldTransformDiffers(initialWorld_);
    });
    if (!dirty) {
        ReportScopedBorrowFailure(component_, dirty.Error(), "test the transform");
        return false;
    }

    return dirty.Value();
}

TeleportMode ScopedMovementUpdate::GetTeleport() const noexcept {
    if (depth_ == 0) {
        return TeleportMode::None;
    }

    auto teleport =
        world_->With<SceneComponent>(component_, [this](SceneComponent& scene) noexcept {
            return scene.ScopedMovementTeleport(depth_, serial_);
        });
    if (!teleport) {
        ReportScopedBorrowFailure(component_, teleport.Error(), "read the teleport mode");
        return TeleportMode::None;
    }

    return teleport.Value();
}

} // namespace rocks
