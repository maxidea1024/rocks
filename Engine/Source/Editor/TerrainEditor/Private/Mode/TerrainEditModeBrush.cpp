// 지형 편집 모드의 붓: 표시, 원형 붓의 누름, 크기와 감쇠와 세기
// 바꾸기(Docs/Design/Terrain 7.9.4절과 8.9.3절).
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainBrushSizing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainComponentOps.h>

namespace rocks {

namespace {

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView BrushSizeTitle("Change Brush Size");
constexpr StringView BrushFalloffTitle("Change Brush Falloff");
constexpr StringView BrushStrengthTitle("Change Brush Strength");
constexpr StringView BrushSizingTitle("Change Brush Size And Falloff");

} // namespace

// --- 원형 붓의 누름

void TerrainEditMode::BeginBrush(const Ray<double>& ray, bool isShift) noexcept {
    const Optional<TerrainSculptTool> tool = TerrainSculptToolOf(kind_);
    const Optional<TerrainToolHit> hit = target_->HitSurface(ray);
    const Optional<TerrainToolPreferences::Values> values =
        hit ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    if (!tool || !values ||
        !brush_->Begin(*tool, *hit, isShift, values->sculpt, TerrainStrokeBrush{})) {
        return;
    }

    appliesWithoutMoving_ = values->applyWithoutMovingSculpt;
    press_ = Press::Brush;
}

void TerrainEditMode::UpdateBrushValues() noexcept {
    // 읽지 못하면(Error 로그) 앞 값으로 이어 간다.
    if (const Optional<TerrainToolPreferences::Values> values = ReadValues()) {
        brush_->SetValues(values->sculpt, TerrainStrokeBrush{});
        appliesWithoutMoving_ = values->applyWithoutMovingSculpt;
    }
}

bool TerrainEditMode::IsPressStopped() const noexcept {
    switch (press_) {
    case Press::Stroke:
    case Press::Brush:
    case Press::Border:
        return Block() != TerrainEditBlock::None;
    case Press::Sizing:
        return !modes_.CanEdit();
    case Press::None:
    case Press::Blocked:
    case Press::Ignored:
        break;
    }

    return false;
}

// --- 크기, 감쇠, 세기

int32 TerrainEditMode::BrushSize() const noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values ? values->brushComponentSize : TerrainToolSettings::MinBrushComponentSize;
}

// 아래 셋은 실패를 문서가 로그로 남긴다. 끝에 닿은 채 누르고 있는 key는 같은 값이라 기록이 없다.
// 바뀌면 문서의 알림이 붓을 다시 보게 한다.

void TerrainEditMode::StepBrushSize(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0) {
        return;
    }

    if (!IsSculpting()) {
        const int32 next = math::Clamp(values->brushComponentSize + step,
                                       TerrainToolSettings::MinBrushComponentSize,
                                       TerrainToolSettings::MaxBrushComponentSize);
        if (next != values->brushComponentSize) {
            (void)document_->SetBrushComponentSize(next);
        }

        return;
    }

    TerrainSculptValues sculpt = values->sculpt;
    sculpt.brushRadius =
        TerrainBrushSizing::Radius(sculpt.brushRadius, step > 0, preferences_->BrushSizeUiMax());
    SetSculptValues(*values, sculpt, BrushSizeTitle);
}

void TerrainEditMode::StepBrushFalloff(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || !IsSculpting()) {
        return;
    }

    TerrainSculptValues sculpt = values->sculpt;
    sculpt.brushFalloff = TerrainBrushSizing::Falloff(sculpt.brushFalloff, step > 0);
    SetSculptValues(*values, sculpt, BrushFalloffTitle);
}

void TerrainEditMode::StepBrushStrength(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || !IsSculpting()) {
        return;
    }

    TerrainSculptValues sculpt = values->sculpt;
    sculpt.strength = TerrainBrushSizing::Strength(sculpt.strength, step > 0);
    SetSculptValues(*values, sculpt, BrushStrengthTitle);
}

void TerrainEditMode::SetSculptValues(const TerrainToolPreferences::Values& now,
                                      const TerrainSculptValues& next, StringView title) noexcept {
    if (next == now.sculpt || !document_->SetSculpt(next, title)) {
        return;
    }

    // 누르는 동안에는 다음 Tick이 없을 수 있다(멈춘 채 적용을 끈 때).
    RefreshBrush();
}

bool TerrainEditMode::PressSizing(const editor::EditorViewportView& view,
                                  const editor::EditorViewportPointer& pointer) noexcept {
    const editor::EditorViewportModifiers& held = pointer.modifiers;
    if (pointer.button != editor::EditorViewportButton::Right || !held.control || !held.alt ||
        held.shift || held.super || !modes_.CanEdit()) {
        return false;
    }

    RefreshStale();
    if (kind_ == TerrainToolKind::New) {
        return false;
    }

    // 시작하지 못해도 누름을 먹는다. 넘기면 카메라가 움직인다.
    press_ = Press::Ignored;
    auto scope = UniquePtr<editor::TransactionScope>::TryMake(allocator_, document_->History(),
                                                              BrushSizingTitle);
    if (scope && scope.Value()->IsOpen()) {
        sizing_ = Move(scope.Value());
        press_ = Press::Sizing;
    } else {
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", BrushSizingTitle);
    }

    sizingPixel_ = pointer.pixel;
    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    RefreshHover(view);
    RefreshBrush();
    return true;
}

void TerrainEditMode::DragSizing(const Vec2d& pixel) noexcept {
    const Vec2d moved = pixel - sizingPixel_;
    sizingPixel_ = pixel;
    // 얼마나 움직였는지와 상관없이 한 걸음이다(UE). 화면의 y는 아래로 커진다.
    if (math::Abs(moved.x) >= math::Abs(moved.y)) {
        StepBrushSize(moved.x > 0.0 ? 1 : (moved.x < 0.0 ? -1 : 0));
    } else {
        StepBrushFalloff(moved.y < 0.0 ? 1 : -1);
    }
}

void TerrainEditMode::CancelSizing() noexcept {
    if (auto cancelled = sizing_->Cancel(); !cancelled) {
        Log::Error(LogTerrainEditor, "The terrain brush size could not be restored: {Error}",
                   ErrorCodeName(cancelled.Error()));
    }

    sizing_.Reset();
}

// --- 표시

void TerrainEditMode::ShowToolDisplay(const TerrainToolPreferences::Values* values) noexcept {
    TerrainWorldDisplay* display = target_->Display();
    if (display == nullptr) {
        return;
    }

    TerrainToolDisplay shown;
    if (const TerrainTool* tool = ActiveTool()) {
        shown = tool->Display();
    } else if (values != nullptr) {
        shown = {.showRegion = true,
                 .useMask = values->sculpt.usesRegion,
                 .invertMask = values->sculpt.invertsRegion};
    }

    display->SetToolDisplay(shown);
}

void TerrainEditMode::ClearBrush() noexcept {
    isCircleShown_ = false;
    brushKeys_.Clear();
    brushComponents_.Clear();
    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->ClearBrush();
    }
}

void TerrainEditMode::RefreshBrush() noexcept {
    if (IsSculpting()) {
        RefreshCircleBrush();
        return;
    }

    TerrainTool* tool = ActiveTool();
    if (tool == nullptr || !hover_ || !modes_.CanEdit()) {
        ClearBrush();
        return;
    }

    const Optional<TerrainToolHit> hit = tool->Locate(*target_, *hover_);
    if (!hit) {
        ClearBrush();
        return;
    }

    if (auto shown = ShowBrush(*tool, *hit); !shown) {
        Log::Error(LogTerrainEditor, "The terrain brush could not be shown: {Error}",
                   ErrorCodeName(shown.Error()));
        ClearBrush();
    }
}

void TerrainEditMode::RefreshCircleBrush() noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values) {
        ClearBrush();
        return;
    }

    // 영역 설정은 붓이 지형 밖에 있어도 바로 보인다.
    ShowToolDisplay(&*values);
    TerrainWorldDisplay* display = target_->Display();
    const double spacing = target_->VertexSpacing();
    const Optional<TerrainToolHit> hit = hover_ && display != nullptr && modes_.CanEdit()
                                             ? target_->HitSurface(*hover_)
                                             : Optional<TerrainToolHit>();
    if (!hit || !(spacing > 0.0)) {
        ClearBrush();
        return;
    }

    NoteFlattenHover(*hit);
    const TerrainSculptValues& sculpt = values->sculpt;
    const TerrainBrushDisplay brush{
        .center = Vec2(static_cast<float>(hit->position.x), static_cast<float>(hit->position.y)),
        .radius = static_cast<float>(static_cast<double>(sculpt.brushRadius) / spacing),
        .falloff = sculpt.brushFalloff,
        .shape = sculpt.brushShape,
        .canPaint = Block() == TerrainEditBlock::None};
    if (auto shown = display->SetBrush(target_->TerrainGuid(), brush); !shown) {
        Log::Error(LogTerrainEditor, "The terrain brush could not be shown: {Error}",
                   ErrorCodeName(shown.Error()));
        ClearBrush();
        return;
    }

    isCircleShown_ = true;
}

Result<void> TerrainEditMode::ShowBrush(const TerrainTool& tool,
                                        const TerrainToolHit& hit) noexcept {
    const IntRect rect =
        TerrainComponentBrushKeys(hit.position, target_->ComponentSizeQuads(), BrushSize());
    brushKeys_.Clear();
    for (int32 y = rect.min.y; y < rect.max.y; ++y) {
        for (int32 x = rect.min.x; x < rect.max.x; ++x) {
            if (auto added = brushKeys_.TryPushBack(IntVec2(x, y)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    TerrainWorldDisplay* display = target_->Display();
    if (display == nullptr) {
        return Result<void>::Success();
    }

    if (!tool.ShowsBrushComponents()) {
        display->ClearBrush();
        return Result<void>::Success();
    }

    if (auto found = target_->ComponentsAt(brushKeys_.View(), brushComponents_); !found) {
        return found;
    }

    return display->SetComponentBrush(target_->TerrainGuid(), brushComponents_.View(), true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
