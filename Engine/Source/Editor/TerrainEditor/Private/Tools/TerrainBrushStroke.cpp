// 붓 도구 누름 하나의 진행(Docs/Design/Terrain 8.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainBrushStroke.h"
#include "TerrainToolTable.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks {

TerrainBrushStroke::TerrainBrushStroke(TerrainToolTarget& target,
                                       TerrainLayerHardnessSource& hardness) noexcept
    : target_(target), hardness_(hardness) {
}

TerrainBrushStroke::~TerrainBrushStroke() {
    if (IsActive()) {
        End();
    }
}

bool TerrainBrushStroke::Begin(TerrainSculptTool tool, const TerrainToolHit& hit, bool isShift,
                               const TerrainSculptValues& values,
                               const TerrainStrokeBrush& brush) noexcept {
    ROCKS_ASSERT(!IsActive());
    auto transaction = UniquePtr<TerrainToolTransaction>::TryMake(TerrainAllocator(), target_,
                                                                  TerrainSculptTitle(tool));
    if (!transaction) {
        Log::Error(LogTerrainEditor, "\"{Title}\" could not start: {Error}",
                   TerrainSculptTitle(tool), ErrorCodeName(transaction.Error()));
        return false;
    }

    transaction_ = Move(transaction.Value());
    tool_ = tool;
    sculpt_ = TerrainSculptStroke(tool, target_.TerrainGuid(), target_.EditLayer());
    sculpt_->SetHardnessSource(&hardness_);
    SetValues(values, brush);
    stillSeconds_ = 0.0;
    Add(hit.position, isShift);
    Apply(PressSeconds);
    return true;
}

void TerrainBrushStroke::AddRay(const Ray<double>& ray, bool isShift) noexcept {
    if (!IsActive()) {
        return;
    }

    const Optional<TerrainToolHit> hit = target_.HitSurface(ray);
    if (!hit) {
        return;
    }

    // 같은 자리라도 앞의 것을 이미 적용했으면 다시 받는다(UE).
    if (positions_.IsEmpty() || !(hit->position == last_)) {
        Add(hit->position, isShift);
    }

    stillSeconds_ = 0.0;
}

void TerrainBrushStroke::Add(const Vec2d& position, bool isShift) noexcept {
    last_ = position;
    if (auto added = positions_.TryPushBack({.position = position, .isInverted = isShift});
        !added) {
        Fail(added.Error());
    }
}

void TerrainBrushStroke::Apply(double seconds) noexcept {
    if (!IsActive() || positions_.IsEmpty()) {
        return;
    }

    const auto edit = [this, seconds](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto changed = sculpt_->Apply(target_.GetWorld(), values_, strokeBrush_, positions_.View(),
                                      seconds, sink);
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    };
    const Result<void> applied =
        transaction_->Run(TerrainToolTransaction::Edit::CreateLambda(edit));
    positions_.Clear();
    if (!applied) {
        Fail(applied.Error());
    }
}

void TerrainBrushStroke::Tick(double seconds, bool appliesWithoutMoving, bool isShift) noexcept {
    if (!IsActive() || FinishAbandoned()) {
        return;
    }

    if (positions_.IsEmpty() && appliesWithoutMoving && stillSeconds_ >= StillSeconds) {
        Add(last_, isShift);
    }

    Apply(seconds);
    stillSeconds_ += seconds;
}

void TerrainBrushStroke::OnTransactionEnded(uint64 id) noexcept {
    isAbandoned_ = isAbandoned_ || (IsActive() && transaction_->IsTakenBy(id));
}

bool TerrainBrushStroke::FinishAbandoned() noexcept {
    if (!isAbandoned_) {
        return false;
    }

    transaction_->Abandon();
    Clear();
    return true;
}

void TerrainBrushStroke::End(bool appliesPending) noexcept {
    if (!IsActive() || FinishAbandoned()) {
        return;
    }

    if (appliesPending) {
        Apply(PressSeconds);
    }

    if (IsActive()) {
        transaction_->Close();
        Clear();
    }
}

void TerrainBrushStroke::Cancel() noexcept {
    if (!IsActive() || FinishAbandoned()) {
        return;
    }

    transaction_->Cancel();
    Clear();
}

void TerrainBrushStroke::Fail(ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
               TerrainSculptTitle(tool_), ErrorCodeName(error));
    Cancel();
}

void TerrainBrushStroke::Clear() noexcept {
    transaction_.Reset();
    sculpt_.Reset();
    positions_.Clear();
    // 큰 그림을 다음 누름까지 쥐고 있지 않는다.
    strokeBrush_ = {};
    isAbandoned_ = false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
