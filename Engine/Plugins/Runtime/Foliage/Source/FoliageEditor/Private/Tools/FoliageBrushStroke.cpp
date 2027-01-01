#include "FoliageBrushStroke.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageBrushFinder.h"
#include "FoliageToolContext.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Stroke/FoliageBrush.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <FoliageTools/Stroke/FoliageStrokeOutcome.h>

namespace rocks {

FoliageBrushStroke::~FoliageBrushStroke() {
    Cancel();
}

bool FoliageBrushStroke::Begin(FoliageToolKind tool, const Ray<double>& ray,
                               const FoliageToolInput& input) noexcept {
    // 그사이 고친 에셋의 값으로 칠한다.
    context_.types.Reread();
    context_.types.Update();
    if (!context_.types.HasEnabled()) {
        context_.Notify(FoliageEditNoticeKind::NoTypes);
        return false;
    }

    if (!context_.BeginEdit(FoliageEditingTitle)) {
        return false;
    }

    FoliagePaintSettings settings;
    settings.paintDensity = context_.values.paintDensity;
    settings.eraseDensity = context_.values.eraseDensity;
    settings.filter = context_.values.filter;
    settings.gridSize = context_.gridSize;
    auto stroke = FoliageStroke::Begin(context_.world, context_.sink, context_.search,
                                       rocks::Move(settings), context_.TakeSeed());
    if (!stroke) {
        context_.sink.End(false);
        context_.Fail("painted", stroke.Error());
        return false;
    }

    stroke_.Emplace(rocks::Move(stroke.Value()));
    tool_ = tool;
    ray_ = ray;
    input_ = input;
    const bool placesOne =
        tool == FoliageToolKind::Single ||
        (tool == FoliageToolKind::Paint && (context_.values.placesOne || input.placesOne));
    fixedAction_ = placesOne ? Optional<Action>(input.isShift ? Action::Erase : Action::PlaceOne)
                             : Optional<Action>();
    hasPlaced_ = false;
    hadReadyType_ = false;
    refusedByLevel_ = 0;
    wasTruncated_ = false;
    waitedForMesh_ = false;
    Stamp();
    return true;
}

void FoliageBrushStroke::SetHeld(const FoliageToolInput& input) noexcept {
    const float pressure = input_.pressure;
    input_ = input;
    input_.pressure = pressure;
}

FoliageBrushStroke::Action FoliageBrushStroke::CurrentAction() const noexcept {
    if (tool_ == FoliageToolKind::Reapply) {
        return Action::Reapply;
    }

    if (fixedAction_) {
        return *fixedAction_;
    }

    return tool_ == FoliageToolKind::Erase || input_.isShift ? Action::Erase : Action::Paint;
}

Result<Optional<FoliageBrush>> FoliageBrushStroke::FindBrush() const noexcept {
    using Out = Result<Optional<FoliageBrush>>;
    auto found = FindFoliageBrush(context_.world, ray_, context_.values.filter, Current());
    if (!found) {
        return Out::Failure(found.Error());
    }

    if (!found.Value()) {
        return Out::Success({});
    }

    FoliageBrush brush;
    brush.center = found.Value()->position;
    brush.normal = found.Value()->normal;
    brush.radius = context_.values.brushSize;
    brush.pressure = input_.pressure;
    return Out::Success(brush);
}

void FoliageBrushStroke::Stamp() noexcept {
    if (!IsActive()) {
        return;
    }

    const Action action = CurrentAction();
    if (action == Action::PlaceOne && hasPlaced_) {
        return;
    }

    auto brush = FindBrush();
    if (!brush) {
        Abort(brush.Error());
        return;
    }

    if (!brush.Value()) {
        return;
    }

    auto stamped =
        action == Action::PlaceOne ? PlaceOnce(*brush.Value(), false) : StampAll(*brush.Value());
    if (!stamped) {
        Abort(stamped.Error());
    }
}

Result<void> FoliageBrushStroke::StampAll(const FoliageBrush& brush) noexcept {
    Array<const FoliagePaintType*> types(FoliageAllocator());
    if (auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::Enabled); !ready) {
        return ready;
    }

    hadReadyType_ = hadReadyType_ || !types.IsEmpty();
    const Action action = CurrentAction();
    for (const FoliagePaintType* type : types) {
        auto done = action == Action::Erase     ? stroke_->Erase(*type, brush)
                    : action == Action::Reapply ? stroke_->Reapply(*type, brush)
                                                : stroke_->Paint(*type, brush);
        if (!done) {
            return Result<void>::Failure(done.Error());
        }

        Note(done.Value());
    }

    return Result<void>::Success();
}

Result<void> FoliageBrushStroke::PlaceOnce(const FoliageBrush& brush, bool isLast) noexcept {
    return context_.values.cyclesTypes ? PlaceNext(brush) : PlaceEach(brush, isLast);
}

Result<void> FoliageBrushStroke::PlaceNext(const FoliageBrush& brush) noexcept {
    Array<const FoliageToolType*> enabled(FoliageAllocator());
    for (usize index = 0; index < context_.types.Count(); ++index) {
        const FoliageToolType& entry = context_.types.At(index);
        if (entry.isEnabled) {
            if (auto pushed = enabled.TryPushBack(&entry); !pushed) {
                return pushed;
            }
        }
    }

    if (enabled.IsEmpty()) {
        return Result<void>::Success();
    }

    // 값이 틀린 타입에서 멈추지 않게 지나간다. 읽는 중인 타입은 기다린다.
    for (usize tried = 0; tried < enabled.Size(); ++tried) {
        const FoliageToolType& entry = *enabled[context_.nextType % enabled.Size()];
        if (entry.paint) {
            break;
        }

        if (entry.isStale) {
            return Result<void>::Success();
        }

        ++context_.nextType;
    }

    const FoliageToolType& entry = *enabled[context_.nextType % enabled.Size()];
    if (!entry.paint) {
        return Result<void>::Success();
    }

    hadReadyType_ = true;
    hasPlaced_ = true;
    auto placed = stroke_->PlaceOne(*entry.paint, brush);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    Note(placed.Value());
    if (placed.Value().added > 0) {
        ++context_.nextType;
    }

    return Result<void>::Success();
}

Result<void> FoliageBrushStroke::PlaceEach(const FoliageBrush& brush, bool isLast) noexcept {
    // 한 번 누를 때 모든 타입을 한자리에 놓으므로 읽는 중인 것이 끝나기를 기다린다.
    if (!isLast) {
        for (usize index = 0; index < context_.types.Count(); ++index) {
            const FoliageToolType& entry = context_.types.At(index);
            if (entry.isEnabled && entry.isStale && !entry.paint) {
                return Result<void>::Success();
            }
        }
    }

    Array<const FoliagePaintType*> types(FoliageAllocator());
    if (auto ready = context_.types.AppendReady(types, FoliageToolTypes::Which::Enabled); !ready) {
        return ready;
    }

    for (const FoliagePaintType* type : types) {
        hadReadyType_ = true;
        hasPlaced_ = true;
        auto placed = stroke_->PlaceOne(*type, brush);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        Note(placed.Value());
    }

    return Result<void>::Success();
}

void FoliageBrushStroke::Note(const FoliageStrokeOutcome& outcome) noexcept {
    refusedByLevel_ += outcome.refusedByLevel;
    waitedForMesh_ = waitedForMesh_ || outcome.waitingForMesh > 0;
    if (outcome.isTruncated && !wasTruncated_) {
        // 사람이 획을 멈추고 붓을 줄이도록 바로 알린다.
        wasTruncated_ = true;
        context_.Notify(FoliageEditNoticeKind::BrushTooLarge);
    }
}

void FoliageBrushStroke::NotifyOutcome() noexcept {
    if (!hadReadyType_) {
        context_.NotifyUnusableTypes();
    }

    if (refusedByLevel_ > 0) {
        context_.Notify(FoliageEditNoticeKind::ReadOnlyLevel, refusedByLevel_);
    }

    if (waitedForMesh_) {
        context_.Notify(FoliageEditNoticeKind::MeshNotReady);
    }
}

void FoliageBrushStroke::End() noexcept {
    if (!IsActive()) {
        return;
    }

    if (CurrentAction() == Action::PlaceOne && !hasPlaced_) {
        // 읽기를 기다리다 버튼을 뗐다. 읽은 것만 놓는다.
        auto brush = FindBrush();
        auto placed = brush && brush.Value() ? PlaceOnce(*brush.Value(), true)
                      : brush                ? Result<void>::Success()
                                             : Result<void>::Failure(brush.Error());
        if (!placed) {
            Abort(placed.Error());
            return;
        }
    }

    auto finished = stroke_->Finish();
    stroke_.Reset();
    context_.sink.End(finished && finished.Value());
    if (!finished) {
        context_.Fail("painted", finished.Error());
        return;
    }

    NotifyOutcome();
}

void FoliageBrushStroke::Cancel() noexcept {
    if (!IsActive()) {
        return;
    }

    stroke_->Cancel();
    stroke_.Reset();
    context_.sink.End(false);
}

void FoliageBrushStroke::Abort(ErrorCode error) noexcept {
    Cancel();
    context_.Fail("painted", error);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
