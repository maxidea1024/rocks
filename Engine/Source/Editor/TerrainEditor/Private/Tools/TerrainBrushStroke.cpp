// 붓 도구 누름 하나의 진행(Docs/Design/Terrain 8.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainBrushStroke.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks {

TerrainBrushStroke::TerrainBrushStroke(TerrainToolTarget& target) noexcept : target_(target) {
}

TerrainBrushStroke::~TerrainBrushStroke() {
    if (IsActive()) {
        End();
    }
}

bool TerrainBrushStroke::Begin(UniquePtr<TerrainBrushEffect> effect, const TerrainToolHit& hit,
                               const TerrainBrushModifiers& modifiers,
                               const TerrainSculptValues& values, const TerrainPaintValues& paint,
                               const TerrainStrokeBrush& brush) noexcept {
    ROCKS_ASSERT(!IsActive() && effect != nullptr);
    auto transaction =
        UniquePtr<TerrainToolTransaction>::TryMake(TerrainAllocator(), target_, effect->Title());
    if (!transaction) {
        Log::Error(LogTerrainEditor, "\"{Title}\" could not start: {Error}", effect->Title(),
                   ErrorCodeName(transaction.Error()));
        return false;
    }

    transaction_ = Move(transaction.Value());
    effect_ = Move(effect);
    SetValues(values, paint, brush);
    stillSeconds_ = 0.0;
    Add(hit.position, modifiers);
    Apply(PressSeconds);
    return true;
}

void TerrainBrushStroke::AddRay(const Ray<double>& ray,
                                const TerrainBrushModifiers& modifiers) noexcept {
    if (!IsActive()) {
        return;
    }

    const Optional<TerrainToolHit> hit = target_.HitSurface(ray);
    if (!hit) {
        return;
    }

    // 같은 자리라도 앞의 것을 이미 적용했으면 다시 받는다(UE).
    if (positions_.IsEmpty() || !(hit->position == last_)) {
        Add(hit->position, modifiers);
    }

    stillSeconds_ = 0.0;
}

void TerrainBrushStroke::Add(const Vec2d& position,
                             const TerrainBrushModifiers& modifiers) noexcept {
    last_ = position;
    if (auto added = positions_.TryPushBack({.position = position,
                                             .isInverted = modifiers.isShift,
                                             .pressure = modifiers.pressure,
                                             .isAlternate = modifiers.isControl});
        !added) {
        Fail(added.Error());
    }
}

void TerrainBrushStroke::Apply(double seconds) noexcept {
    if (!IsActive() || positions_.IsEmpty()) {
        return;
    }

    const auto edit = [this, seconds](TerrainChangeSink& sink) noexcept -> Result<void> {
        return effect_->Apply({.values = values_,
                               .paint = paint_,
                               .brush = strokeBrush_,
                               .positions = positions_.View(),
                               .seconds = seconds},
                              sink);
    };
    const Result<void> applied =
        transaction_->Run(TerrainToolTransaction::Edit::CreateLambda(edit));
    positions_.Clear();
    if (!applied) {
        Fail(applied.Error());
    }
}

void TerrainBrushStroke::Tick(double seconds, bool appliesWithoutMoving,
                              const TerrainBrushModifiers& modifiers) noexcept {
    if (!IsActive() || FinishAbandoned()) {
        return;
    }

    if (positions_.IsEmpty() && appliesWithoutMoving && stillSeconds_ >= StillSeconds) {
        Add(last_, modifiers);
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
    // 다른 편집이 진행 중이라 열지 못한 것은 Transaction이 이미 알렸다.
    if (transaction_->IsOpen() || error != ErrorCode::Busy) {
        Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}", effect_->Title(),
                   ErrorCodeName(error));
    }

    Cancel();
}

void TerrainBrushStroke::Clear() noexcept {
    transaction_.Reset();
    effect_.Reset();
    positions_.Clear();
    // 큰 그림을 다음 누름까지 쥐고 있지 않는다.
    strokeBrush_ = {};
    isAbandoned_ = false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
