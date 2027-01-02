#include "RootRecord.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 루트 기록이 다룰 수 있는 객체인지다(lifecycle Alive이고 파괴 대기가 아님).
bool IsRootRecordLive(World& world, ObjectHandle handle) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), handle);
    return state && state.Value() == ObjectLifecycle::Alive && !world.IsPendingDestroy(handle);
}

} // namespace

RootRecord::RootRecord(World& world, ObjectHandle actor, ObjectHandle before,
                       ObjectHandle after) noexcept
    : world_(world), actor_(actor), before_(before), after_(after) {
}

Result<void> RootRecord::CheckApply() const noexcept {
    return world_.CheckSettle();
}

Result<void> RootRecord::Apply(bool toRedoSide) noexcept {
    moved_ = 0;
    if (!HasEffect()) {
        return Result<void>::Success();
    }

    // toRedoSide는 적용 뒤 기록이 쥘 쪽이다(undo면 참 — World는 전 루트로 간다).
    const ObjectHandle target = toRedoSide ? before_ : after_;
    if (!IsRootRecordLive(world_, actor_) ||
        (!target.IsNull() && !IsRootRecordLive(world_, target))) {
        Log::Warning(LogEditorBackend,
                     "Actor #{Slot} or its recorded root component is not alive; its recorded "
                     "root is skipped",
                     actor_.slot);
        return Result<void>::Success();
    }

    auto set = world_.With<Actor>(actor_, [target](Actor& actor) noexcept {
        if (actor.RootComponent() == target) {
            return Result<bool>::Success(false);
        }

        auto assigned = actor.SetRootComponent(target);
        return assigned ? Result<bool>::Success(true) : Result<bool>::Failure(assigned.Error());
    });
    if (!set) {
        return Result<void>::Failure(set.Error());
    }

    moved_ = set.Value() ? 1 : 0;
    return Result<void>::Success();
}

usize RootRecord::AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept {
    return moved_;
}

bool RootRecord::Covers(ObjectHandle) const noexcept {
    return false;
}

Result<bool> RootRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    if (!HasEffect()) {
        return Result<bool>::Success(false);
    }

    // 끝난 루트를 null로 두면 되쓰기가 Actor의 루트를 비운다.
    if (table.IsEnded(actor_) || table.IsEnded(before_) || table.IsEnded(after_)) {
        actor_ = {};
        before_ = {};
        after_ = {};
        return Result<bool>::Success(true);
    }

    const ObjectHandle actor = table.Map(actor_);
    const ObjectHandle before = table.Map(before_);
    const ObjectHandle after = table.Map(after_);
    const bool changed = actor != actor_ || before != before_ || after != after_;
    actor_ = actor;
    before_ = before;
    after_ = after;
    return Result<bool>::Success(changed);
}

usize RootRecord::BoxCount() const noexcept {
    return HasEffect() ? 1 : 0;
}

void RootRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    if (HasEffect()) {
        visitor.Visit(actor_);
    }
}

Result<void> RootRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    if (!HasEffect()) {
        return Result<void>::Success();
    }

    visitor.Visit(StepClaim{actor_, RootClaimField, StepClaimKind::Write});
    for (const ObjectHandle root : {before_, after_}) {
        if (!root.IsNull()) {
            visitor.Visit(StepClaim{root, {}, StepClaimKind::Use});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
