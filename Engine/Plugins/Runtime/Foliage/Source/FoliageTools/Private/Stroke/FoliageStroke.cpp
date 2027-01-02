#include <FoliageTools/Stroke/FoliageStroke.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageStrokeState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/FoliageSettings.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>

namespace rocks {

namespace {

bool IsFoliageBrushFinite(const FoliageBrush& brush) noexcept {
    return brush.center.IsFinite() && brush.normal.IsFinite() && math::IsFinite(brush.radius) &&
           math::IsFinite(brush.pressure);
}

} // namespace

FoliageStroke::State::State(World& ownerWorld, FoliageChangeSink& changeSink,
                            FoliageInstanceSearch& instanceSearch,
                            FoliagePaintSettings&& paintSettings, uint64 seed) noexcept
    : world(ownerWorld), sink(changeSink), search(instanceSearch), settings(Move(paintSettings)),
      random(seed), tracer(ownerWorld), colors(ownerWorld), weights(ownerWorld),
      edits(ownerWorld, instanceSearch), bases(ownerWorld) {
}

void FoliageStroke::State::Revert() noexcept {
    edits.Revert();
    if (!spawnedCells.IsEmpty()) {
        sink.Discard(world, spawnedCells.View());
    }
}

FoliageStroke::FoliageStroke(UniquePtr<State>&& state) noexcept : state_(Move(state)) {
}

FoliageStroke::FoliageStroke(FoliageStroke&& other) noexcept = default;

FoliageStroke::~FoliageStroke() noexcept {
    Cancel();
}

Result<FoliageStroke> FoliageStroke::Begin(World& world, FoliageChangeSink& sink,
                                           FoliageInstanceSearch& search,
                                           FoliagePaintSettings&& settings, uint64 seed) noexcept {
    using Out = Result<FoliageStroke>;
    if (settings.gridSize < FoliageSettings::MinGridSize ||
        settings.gridSize > FoliageSettings::MaxGridSize) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made =
        UniquePtr<State>::TryMake(FoliageAllocator(), world, sink, search, Move(settings), seed);
    return made ? Out::Success(FoliageStroke(Move(made.Value()))) : Out::Failure(made.Error());
}

Result<void> FoliageStroke::CheckOpen() noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto recording = state_->sink.CheckRecording();
    if (!recording) {
        Cancel();
    }

    return recording;
}

Result<FoliageStrokeOutcome> FoliageStroke::Paint(const FoliagePaintType& type,
                                                  const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    return IsFoliageBrushFinite(brush) && brush.radius > 0.0
               ? state_->Paint(type, brush)
               : Out::Failure(ErrorCode::InvalidArgument);
}

Result<FoliageStrokeOutcome> FoliageStroke::PlaceOne(const FoliagePaintType& type,
                                                     const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    return IsFoliageBrushFinite(brush) ? state_->PlaceOne(type, brush)
                                       : Out::Failure(ErrorCode::InvalidArgument);
}

Result<FoliageStrokeOutcome> FoliageStroke::Erase(const FoliagePaintType& type,
                                                  const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    return IsFoliageBrushFinite(brush) && brush.radius > 0.0
               ? state_->Erase(type, brush)
               : Out::Failure(ErrorCode::InvalidArgument);
}

Result<FoliageStrokeOutcome> FoliageStroke::Reapply(const FoliagePaintType& type,
                                                    const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    return IsFoliageBrushFinite(brush) && brush.radius > 0.0
               ? state_->Reapply(type, brush)
               : Out::Failure(ErrorCode::InvalidArgument);
}

Result<uint64> FoliageStroke::EstimateFill(const FoliagePaintType& type,
                                           ObjectHandle actor) noexcept {
    auto open = CheckOpen();
    return open ? state_->EstimateFill(type, actor) : Result<uint64>::Failure(open.Error());
}

Result<FoliageStrokeOutcome> FoliageStroke::Fill(const FoliagePaintType& type,
                                                 ObjectHandle actor) noexcept {
    auto open = CheckOpen();
    return open ? state_->FillActor(type, actor)
                : Result<FoliageStrokeOutcome>::Failure(open.Error());
}

Result<FoliageStrokeOutcome> FoliageStroke::EraseOnActor(const FoliagePaintType& type,
                                                         ObjectHandle actor) noexcept {
    auto open = CheckOpen();
    return open ? state_->EraseOnActor(type, actor)
                : Result<FoliageStrokeOutcome>::Failure(open.Error());
}

Result<FoliageStrokeOutcome>
FoliageStroke::Replace(Span<const FoliageSpawnedVolume> volumes,
                       const FoliageSpawnDifference& difference) noexcept {
    auto open = CheckOpen();
    return open ? state_->Replace(volumes, difference)
                : Result<FoliageStrokeOutcome>::Failure(open.Error());
}

bool FoliageStroke::HasPlaced(const FoliageInstanceKey& key) const noexcept {
    return state_ && state_->edits.IsAdded(key);
}

Result<bool> FoliageStroke::Finish() noexcept {
    using Out = Result<bool>;
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    auto committed = state_->edits.Commit(state_->sink);
    if (!committed || !committed.Value()) {
        // 바뀐 것이 없는데 새로 만든 칸이 있으면 비어 있다. 함께 지운다.
        Cancel();
        return committed;
    }

    state_.Reset();
    return committed;
}

void FoliageStroke::Cancel() noexcept {
    if (state_) {
        state_->Revert();
        state_.Reset();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
