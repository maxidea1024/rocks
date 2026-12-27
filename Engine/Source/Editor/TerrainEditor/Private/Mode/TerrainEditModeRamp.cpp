// 지형 편집 모드의 경사로 도구: 누름, 적용, 폭(Docs/Design/Terrain 8.9.5절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainBrushSizing.h"
#include "../Tools/TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <TerrainTools/World/TerrainRampOps.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView RampApplyTitle("Terrain Editing: Add ramp");
// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView RampWidthTitle("Change Ramp Width");

} // namespace

// --- 점

void TerrainEditMode::BeginRamp(const editor::EditorViewportProjection& projection,
                                const Vec2d& pixel) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (values && ramp_->Press(projection, pixel, values->sculpt.rampWidth)) {
        press_ = Press::Ramp;
        // 패널의 단추가 점을 따른다.
        modes_.RequestUpdate();
    }
}

void TerrainEditMode::ResetRamp() noexcept {
    if (kind_ != TerrainToolKind::Ramp) {
        return;
    }

    FinishPress();
    ramp_->Clear();
    modes_.RequestUpdate();
}

bool TerrainEditMode::SnapRampPoint() noexcept {
    if (kind_ != TerrainToolKind::Ramp || !modes_.CanEdit() || ramp_->Selected() < 0) {
        return false;
    }

    // 끄는 동안과 지형 밖에서는 옮기지 않는다. 키는 그래도 받는다(UE).
    (void)ramp_->SnapSelected();
    modes_.RequestUpdate();
    return true;
}

Result<void> TerrainEditMode::AppendRamp(editor::SceneViewElements& elements) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values ? ramp_->AppendElements(values->sculpt.rampWidth, values->sculpt.rampSideFalloff,
                                          elements)
                  : Result<void>::Success();
}

// --- 적용

TerrainEditBlock TerrainEditMode::RampBlock() const noexcept {
    const TerrainEditBlock block = Block();
    if (block != TerrainEditBlock::None) {
        return block;
    }

    const TerrainEditBlock layer = LayerBlock();
    if (layer != TerrainEditBlock::None) {
        return layer;
    }

    return ramp_->HasRamp() ? TerrainEditBlock::None : TerrainEditBlock::NoRampPoints;
}

bool TerrainEditMode::CanApplyRamp() const noexcept {
    return kind_ == TerrainToolKind::Ramp && modes_.CanEdit() && ramp_->HasRamp();
}

void TerrainEditMode::ApplyRamp(const ui::Element& from) noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 경사로가 병합된 높이를 읽는다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (kind_ != TerrainToolKind::Ramp || !modes_.CanEdit() || ramp_->IsDragging()) {
        return;
    }

    if (const TerrainEditBlock block = RampBlock(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return;
    }

    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    const Optional<TerrainRamp> ramp =
        values ? ramp_->MakeRamp(values->sculpt.rampWidth, values->sculpt.rampSideFalloff)
               : Optional<TerrainRamp>();
    if (!ramp) {
        return;
    }

    const bool combinesLayers = values->sculpt.combinesLayers;
    TerrainToolTransaction transaction(*target_, RampApplyTitle);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto changed = AddTerrainRamp(target_->GetWorld(), target_->TerrainGuid(),
                                      target_->EditLayer(), *ramp, combinesLayers, sink);
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
                       RampApplyTitle, ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        return;
    }

    transaction.Close();
}

// --- 폭

void TerrainEditMode::StepRampWidth(const TerrainToolPreferences::Values& now,
                                    int32 step) noexcept {
    TerrainSculptValues sculpt = now.sculpt;
    sculpt.rampWidth = TerrainBrushSizing::RampWidth(sculpt.rampWidth, step > 0);
    SetSculptValues(now, sculpt, RampWidthTitle);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
