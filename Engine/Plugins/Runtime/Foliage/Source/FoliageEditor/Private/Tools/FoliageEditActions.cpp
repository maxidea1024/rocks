#include "FoliageEditActions.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Selection/FoliageSelectionStep.h"
#include "FoliageToolContext.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Edit/FoliageInstanceEdit.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Edit/FoliageSnapOutcome.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <FoliageTools/Stroke/FoliageStrokeOutcome.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView FoliageSnapTitle = "Snap Foliage To Ground";

FoliagePaintSettings FillSettingsOf(const FoliageToolContext& context) noexcept {
    FoliagePaintSettings settings;
    settings.paintDensity = context.values.paintDensity;
    settings.filter = context.values.filter;
    settings.gridSize = context.gridSize;
    return settings;
}

} // namespace

// --- 고르기

void FoliageEditActions::Pick(const Optional<FoliageInstanceKey>& key, bool toggles) noexcept {
    if (!key) {
        if (!toggles) {
            ClearSelection();
        }

        return;
    }

    auto next = context_.selection->current.Combine(Span<const FoliageInstanceKey>(&*key, 1),
                                                    toggles ? FoliageSelectionChange::Toggle
                                                            : FoliageSelectionChange::Replace);
    if (!next) {
        context_.Fail("selected", next.Error());
        return;
    }

    (void)context_.Select(Move(next.Value()));
}

void FoliageEditActions::SelectAll() noexcept {
    const auto* foliage = context_.world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return;
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    auto listed = foliage->AppendCells(cells);
    for (usize index = 0; listed && index < cells.Size(); ++index) {
        const ObjectHandle cell = cells[index];
        // 지우는 중인 칸은 With가 실패한다. 없는 것으로 본다.
        (void)context_.world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& value) noexcept {
                for (usize block = 0; listed && block < value.Blocks().Size(); ++block) {
                    const Array<FoliageInstance>& plants = value.Blocks()[block].instances;
                    listed = keys.TryReserve(keys.Size() + plants.Size());
                    for (usize at = 0; listed && at < plants.Size(); ++at) {
                        (void)keys.TryPushBack(
                            FoliageInstanceKey{cell, static_cast<uint32>(block), plants[at].id});
                    }
                }
            });
    }

    auto all = listed ? FoliageSelection::Make(keys.View())
                      : Result<FoliageSelection>::Failure(listed.Error());
    if (!all) {
        context_.Fail("selected", all.Error());
        return;
    }

    (void)context_.Select(Move(all.Value()));
}

void FoliageEditActions::ClearSelection() noexcept {
    (void)context_.Select(FoliageSelection());
}

Result<Array<FoliageInstanceKey>> FoliageEditActions::PresentKeys() const noexcept {
    using Out = Result<Array<FoliageInstanceKey>>;
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    auto listed = context_.selection->current.AppendPresent(context_.world, keys);
    return listed ? Out::Success(Move(keys)) : Out::Failure(listed.Error());
}

bool FoliageEditActions::HasPresentSelection() const noexcept {
    if (context_.selection->current.IsEmpty()) {
        return false;
    }

    const auto keys = PresentKeys();
    return keys && !keys.Value().IsEmpty();
}

// --- 고른 것 고치기

void FoliageEditActions::RemoveSelected() noexcept {
    auto keys = PresentKeys();
    if (!keys) {
        context_.Fail("removed", keys.Error());
        return;
    }

    if (keys.Value().IsEmpty() || !context_.BeginEdit(FoliageEditingTitle)) {
        return;
    }

    usize refused = 0;
    bool isChanged = false;
    const auto remove = [&]() noexcept -> Result<void> {
        auto edit = FoliageInstanceEdit::Begin(context_.world, context_.sink, keys.Value().View());
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        refused = edit.Value().RefusedByLevel();
        if (auto removed = edit.Value().Remove(); !removed) {
            return removed;
        }

        Array<FoliageKeyChange> changes(FoliageAllocator());
        auto finished = edit.Value().Finish(changes);
        isChanged = finished && finished.Value();
        return finished ? Result<void>::Success() : Result<void>::Failure(finished.Error());
    };
    // 지운 것은 고른 채로 둔다. 되돌리면 다시 골라져 있다.
    const Result<void> removed = remove();
    context_.sink.End(isChanged);
    if (!removed) {
        context_.Fail("removed", removed.Error());
        return;
    }

    if (refused > 0) {
        context_.Notify(FoliageEditNoticeKind::ReadOnlyLevel, refused);
    }
}

void FoliageEditActions::SnapSelected() noexcept {
    if (HasPresentSelection()) {
        // 법선에 맞추는지와 바닥을 기억하는지를 타입의 지금 값에서 읽는다.
        context_.types.Reread();
        isSnapWanted_ = true;
        settleTicks_ = math::Max(settleTicks_, 1);
    }
}

void FoliageEditActions::Snap() noexcept {
    isSnapWanted_ = false;
    auto keys = PresentKeys();
    Array<const FoliagePaintType*> types(FoliageAllocator());
    auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::All);
    if (!keys || !ready) {
        context_.Fail("snapped to the ground", !keys ? keys.Error() : ready.Error());
        return;
    }

    if (keys.Value().IsEmpty() || !context_.BeginEdit(FoliageSnapTitle)) {
        return;
    }

    usize refused = 0;
    bool isChanged = false;
    FoliageSnapOutcome outcome;
    const auto snap = [&]() noexcept -> Result<void> {
        auto edit = FoliageInstanceEdit::Begin(context_.world, context_.sink, keys.Value().View());
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        refused = edit.Value().RefusedByLevel();
        auto snapped = edit.Value().SnapToGround(types.View());
        if (!snapped) {
            return Result<void>::Failure(snapped.Error());
        }

        outcome = snapped.Value();
        Array<FoliageKeyChange> changes(FoliageAllocator());
        auto finished = edit.Value().Finish(changes);
        if (!finished) {
            return Result<void>::Failure(finished.Error());
        }

        isChanged = finished.Value();
        auto next = context_.selection->current.Renamed(changes.View());
        return next ? FoliageSelectionStep::Change(context_.history, context_.selection,
                                                   Move(next.Value()))
                    : Result<void>::Failure(next.Error());
    };
    const Result<void> snapped = snap();
    context_.sink.End(isChanged && snapped);
    if (!snapped) {
        context_.Fail("snapped to the ground", snapped.Error());
        return;
    }

    if (refused > 0) {
        context_.Notify(FoliageEditNoticeKind::ReadOnlyLevel, refused);
    }

    if (outcome.missed > 0) {
        context_.Notify(FoliageEditNoticeKind::SnapMissed, outcome.missed);
    }

    if (outcome.waitingForType > 0) {
        context_.Notify(FoliageEditNoticeKind::SnapWaiting, outcome.waitingForType);
    }
}

// --- 틀린 것 찾기

void FoliageEditActions::FindInvalid() noexcept {
    ClearSelection();
    context_.types.Reread();
    invalid_.Reset();
    isInvalidWanted_ = true;
    settleTicks_ = math::Max(settleTicks_, 1);
}

void FoliageEditActions::StepInvalid() noexcept {
    const auto fail = [this](ErrorCode error) noexcept {
        invalid_.Reset();
        isInvalidWanted_ = false;
        context_.Fail("checked", error);
    };
    if (!invalid_) {
        auto begun = FoliageInvalidSearch::Begin(context_.world);
        if (!begun) {
            fail(begun.Error());
            return;
        }

        invalid_.Emplace(Move(begun.Value()));
    }

    Array<const FoliagePaintType*> types(FoliageAllocator());
    if (auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::All); !ready) {
        fail(ready.Error());
        return;
    }

    auto isDone = invalid_->Step(types.View(), InvalidChecksPerTick);
    if (!isDone) {
        fail(isDone.Error());
        return;
    }

    if (!isDone.Value()) {
        return;
    }

    auto found = FoliageSelection::Make(invalid_->Found());
    const usize undecided = invalid_->Undecided();
    if (!found) {
        fail(found.Error());
        return;
    }

    invalid_.Reset();
    isInvalidWanted_ = false;
    if (found.Value().IsEmpty() && undecided == 0) {
        context_.Notify(FoliageEditNoticeKind::NoInvalid);
    }

    if (undecided > 0) {
        context_.Notify(FoliageEditNoticeKind::InvalidUndecided, undecided);
    }

    (void)context_.Select(Move(found.Value()));
}

// --- 액터 하나를 통째로

Optional<uint64> FoliageEditActions::EstimateFill(ObjectHandle actor) noexcept {
    context_.types.Reread();
    context_.types.Update();
    Array<const FoliagePaintType*> types(FoliageAllocator());
    if (auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::Enabled); !ready) {
        context_.Fail("estimated", ready.Error());
        return {};
    }

    if (types.IsEmpty()) {
        context_.NotifyUnusableTypes();
        return {};
    }

    if (!context_.BeginEdit(FoliageEditingTitle)) {
        return {};
    }

    uint64 total = 0;
    const auto estimate = [&]() noexcept -> Result<void> {
        auto stroke = FoliageStroke::Begin(context_.world, context_.sink, context_.search,
                                           FillSettingsOf(context_), context_.seed);
        if (!stroke) {
            return Result<void>::Failure(stroke.Error());
        }

        for (const FoliagePaintType* type : types) {
            auto count = stroke.Value().EstimateFill(*type, actor);
            if (!count) {
                return Result<void>::Failure(count.Error());
            }

            total += count.Value();
        }

        return Result<void>::Success();
    };
    // 어림만 했으므로 남길 것이 없다.
    const Result<void> estimated = estimate();
    context_.sink.End(false);
    if (!estimated && estimated.Error() == ErrorCode::NotReady) {
        context_.Notify(FoliageEditNoticeKind::MeshNotReady);
        return {};
    }

    if (!estimated) {
        context_.Fail("estimated", estimated.Error());
        return {};
    }

    if (total == 0) {
        context_.Notify(FoliageEditNoticeKind::NothingToFill);
        return {};
    }

    return total;
}

void FoliageEditActions::Fill(ObjectHandle actor) noexcept {
    RunOnActor(actor, ActorWork::Fill);
}

void FoliageEditActions::EraseOn(ObjectHandle actor) noexcept {
    RunOnActor(actor, ActorWork::Erase);
}

void FoliageEditActions::RunOnActor(ObjectHandle actor, ActorWork work) noexcept {
    // 묻는 동안에도 타입을 고칠 수 있다.
    context_.types.Reread();
    context_.types.Update();
    Array<const FoliagePaintType*> types(FoliageAllocator());
    if (auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::Enabled); !ready) {
        context_.Fail("filled", ready.Error());
        return;
    }

    if (types.IsEmpty()) {
        context_.NotifyUnusableTypes();
        return;
    }

    if (!context_.BeginEdit(FoliageEditingTitle)) {
        return;
    }

    FoliageStrokeOutcome total;
    bool isChanged = false;
    const auto run = [&]() noexcept -> Result<void> {
        auto stroke = FoliageStroke::Begin(context_.world, context_.sink, context_.search,
                                           FillSettingsOf(context_), context_.TakeSeed());
        if (!stroke) {
            return Result<void>::Failure(stroke.Error());
        }

        for (const FoliagePaintType* type : types) {
            auto done = work == ActorWork::Fill ? stroke.Value().Fill(*type, actor)
                                                : stroke.Value().EraseOnActor(*type, actor);
            if (!done) {
                // 획이 없어지면서 앞의 타입까지 되돌린다.
                return Result<void>::Failure(done.Error());
            }

            total.refusedByLevel += done.Value().refusedByLevel;
            total.waitingForMesh += done.Value().waitingForMesh;
        }

        auto finished = stroke.Value().Finish();
        isChanged = finished && finished.Value();
        return finished ? Result<void>::Success() : Result<void>::Failure(finished.Error());
    };
    const Result<void> done = run();
    context_.sink.End(isChanged);
    if (!done && done.Error() == ErrorCode::CapacityExceeded) {
        context_.Notify(FoliageEditNoticeKind::FillTooMany);
        return;
    }

    if (!done) {
        context_.Fail("filled", done.Error());
        return;
    }

    if (total.refusedByLevel > 0) {
        context_.Notify(FoliageEditNoticeKind::ReadOnlyLevel, total.refusedByLevel);
    }

    if (total.waitingForMesh > 0) {
        context_.Notify(FoliageEditNoticeKind::MeshNotReady);
    }
}

// --- 기다림

void FoliageEditActions::Tick() noexcept {
    if (settleTicks_ > 0) {
        --settleTicks_;
        return;
    }

    if (!NeedsTick() || context_.types.IsWaiting() || context_.sink.IsOpen()) {
        return;
    }

    if (isSnapWanted_) {
        Snap();
    } else {
        StepInvalid();
    }
}

void FoliageEditActions::OnFoliageChanged() noexcept {
    settleTicks_ = SettleTicks;
    invalid_.Reset();
}

void FoliageEditActions::Forget() noexcept {
    isSnapWanted_ = false;
    isInvalidWanted_ = false;
    invalid_.Reset();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
