// 지형 편집 모드의 붓: 종류, 표시, 붓 도구의 누름, 붓 값 바꾸기(Docs/Design/Terrain 7.9.4절,
// 8.9.3절, 8.9.4절, 8.9.6절). 칠하는 도구만의 것은 TerrainEditModePaint.cpp에 있다.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainBrushSizing.h"
#include "../Tools/TerrainHoleEffect.h"
#include "../Tools/TerrainPasteEffect.h"
#include "../Tools/TerrainRegionEffect.h"
#include "../Tools/TerrainSculptEffect.h"

#include <Core/Assert.h>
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
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <UiFramework/Application/Application.h>

namespace rocks {

namespace {

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView BrushSizeTitle("Change Brush Size");
constexpr StringView BrushFalloffTitle("Change Brush Falloff");
constexpr StringView BrushStrengthTitle("Change Brush Strength");
constexpr StringView BrushRotationTitle("Change Brush Rotation");
constexpr StringView BrushSizingTitle("Change Brush Size And Falloff");

} // namespace

// --- 붓 종류

bool TerrainEditMode::SetBrushKind(TerrainBrushKind kind) noexcept {
    bool isValid = false;
    for (const TerrainBrushKind one : TerrainBrushesOf(kind_)) {
        isValid = isValid || one == kind;
    }

    if (!isValid || kind == BrushKind()) {
        return isValid;
    }

    FinishPress();
    ClearBrush();
    brushKinds_[static_cast<usize>(kind_)] = kind;
    direction_.ForgetPosition();
    RefreshBrush();
    modes_.RequestUpdate();
    return true;
}

bool TerrainEditMode::UsesBrushFalloff() const noexcept {
    const TerrainBrushKind brush = BrushKind();
    return UsesBrush() && (brush == TerrainBrushKind::Circle ||
                           brush == TerrainBrushKind::Pattern || brush == TerrainBrushKind::Region);
}

bool TerrainEditMode::UsesBrushStrength() const noexcept {
    return UsesTerrainBrushStrength(kind_) && BrushKind() != TerrainBrushKind::Region;
}

bool TerrainEditMode::CanRotateBrush() const noexcept {
    const TerrainBrushKind brush = BrushKind();
    if (brush != TerrainBrushKind::Alpha && brush != TerrainBrushKind::Pattern) {
        return false;
    }

    // 따라 도는 Alpha와 World 자리의 Pattern은 이 각도를 쓰지 않는다.
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values && !(brush == TerrainBrushKind::Alpha ? values->brushImage.followsStroke
                                                        : values->brushImage.usesWorldSpace);
}

SharedPtr<const TerrainBrushImage>
TerrainEditMode::BrushImage(const TerrainToolPreferences::Values& values) const noexcept {
    return TerrainStrokeBrush::UsesImage(BrushKind())
               ? service_.BrushImages().Find(values.brushTexture, values.brushImage.channel)
               : SharedPtr<const TerrainBrushImage>();
}

TerrainStrokeBrush
TerrainEditMode::MakeBrush(const TerrainToolPreferences::Values& values) const noexcept {
    TerrainStrokeBrush brush;
    brush.kind = BrushKind();
    brush.image = BrushImage(values);
    brush.imageValues = values.brushImage;
    brush.strokeAngle = direction_.Angle();
    brush.componentSize = values.brushComponentSize;
    brush.includesBorder = values.brushComponentIncludesBorder;
    // 상자는 붙일 때 TerrainPasteEffect가 준다.
    brush.smoothsRegion = values.region.smoothsEdge;
    return brush;
}

void TerrainEditMode::TrackDirection(const editor::EditorViewportView& view) noexcept {
    const ui::Application* app =
        BrushKind() == TerrainBrushKind::Alpha && hover_ ? ui::Application::Find(view) : nullptr;
    const Optional<TerrainToolHit> hit =
        app != nullptr ? target_->HitSurface(*hover_) : Optional<TerrainToolHit>();
    if (hit) {
        direction_.Move(hit->position, app->ReadClock());
    }
}

// --- 붓 도구의 누름

Result<UniquePtr<TerrainBrushEffect>>
TerrainEditMode::MakeBrushEffect(const TerrainToolPreferences::Values& values) noexcept {
    using Made = Result<UniquePtr<TerrainBrushEffect>>;
    const auto keep = [](auto&& made) noexcept -> Made {
        if (!made) {
            return Made::Failure(made.Error());
        }

        return Made::Success(UniquePtr<TerrainBrushEffect>(Move(made.Value())));
    };
    if (kind_ == TerrainToolKind::Visibility) {
        return keep(
            UniquePtr<TerrainHoleEffect>::TryMake(allocator_, *target_, service_.HoleMasks()));
    }

    if (IsTerrainMaskTool(kind_)) {
        return keep(UniquePtr<TerrainRegionEffect>::TryMake(allocator_, *target_));
    }

    if (kind_ == TerrainToolKind::CopyPaste) {
        return keep(MakePasteEffect());
    }

    if (const Optional<TerrainPaintTool> paint = TerrainPaintToolOf(kind_)) {
        return MakePaintEffect(*paint, values);
    }

    const Optional<TerrainSculptTool> tool = TerrainSculptToolOf(kind_);
    ROCKS_ASSERT(tool.HasValue());
    return keep(UniquePtr<TerrainSculptEffect>::TryMake(allocator_, *target_, *tool,
                                                        service_.LayerHardness()));
}

Result<TerrainEditBlock>
TerrainEditMode::PlaceBlock(const TerrainToolHit& hit,
                            const TerrainToolPreferences::Values& values) noexcept {
    using Checked = Result<TerrainEditBlock>;
    if (kind_ == TerrainToolKind::CopyPaste) {
        return Checked::Success(clip_ ? TerrainEditBlock::None : TerrainEditBlock::NoCopiedRegion);
    }

    if (kind_ != TerrainToolKind::Visibility) {
        return Checked::Success(TerrainEditBlock::None);
    }

    const TerrainBrushPosition position{.position = hit.position};
    const TerrainStrokeBrush brush = MakeBrush(values);
    TerrainHoleEffect effect(*target_, service_.HoleMasks());
    const Result<bool> allowed =
        effect.CanApply({.values = values.sculpt,
                         .paint = values.paint,
                         .brush = brush,
                         .positions = Span<const TerrainBrushPosition>(&position, 1),
                         .seconds = 0.0});
    if (!allowed) {
        return Checked::Failure(allowed.Error());
    }

    return Checked::Success(allowed.Value() ? TerrainEditBlock::None
                                            : TerrainEditBlock::NoHoleMaterial);
}

void TerrainEditMode::BeginBrush(const Ray<double>& ray,
                                 const TerrainBrushModifiers& modifiers) noexcept {
    const Optional<TerrainToolHit> hit = target_->HitSurface(ray);
    if (hit && kind_ == TerrainToolKind::CopyPaste) {
        ImportRegion();
        (void)EnsureRegionPlaced();
    }

    const Optional<TerrainToolPreferences::Values> values =
        hit ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    if (!values) {
        return;
    }

    const Result<TerrainEditBlock> place = PlaceBlock(*hit, *values);
    if (place && place.Value() != TerrainEditBlock::None) {
        press_ = Press::Blocked;
        blocked_ = place.Value();
        return;
    }

    auto effect = place ? MakeBrushEffect(*values)
                        : Result<UniquePtr<TerrainBrushEffect>>::Failure(place.Error());
    if (!effect) {
        Log::Error(LogTerrainEditor, "The terrain brush could not start: {Error}",
                   ErrorCodeName(effect.Error()));
        return;
    }

    if (!brush_->Begin(Move(effect.Value()), *hit, modifiers, ToolValues(*values), values->paint,
                       MakeBrush(*values))) {
        return;
    }

    changesAllowList_ = EditsAllowList(*values);

    appliesWithoutMoving_ = AppliesWithoutMoving(*values);
    press_ = Press::Brush;
}

void TerrainEditMode::UpdateBrushValues() noexcept {
    // 읽지 못하면(Error 로그) 앞 값으로 이어 간다.
    if (const Optional<TerrainToolPreferences::Values> values = ReadValues()) {
        brush_->SetValues(ToolValues(*values), values->paint, MakeBrush(*values));
        appliesWithoutMoving_ = AppliesWithoutMoving(*values);
    }
}

bool TerrainEditMode::IsPressStopped() const noexcept {
    switch (press_) {
    case Press::Stroke:
    case Press::Brush:
    case Press::Border:
    case Press::Ramp:
    case Press::Spline:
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

// --- 크기, 감쇠, 세기, 각도

int32 TerrainEditMode::BrushSize() const noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values ? values->brushComponentSize : TerrainToolSettings::MinBrushComponentSize;
}

// 아래 넷은 실패를 문서가 로그로 남긴다. 끝에 닿은 채 누르고 있는 key는 같은 값이라 기록이 없다.
// 바뀌면 문서의 알림이 붓을 다시 보게 한다.

void TerrainEditMode::StepBrushSize(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || kind_ == TerrainToolKind::Mirror ||
        kind_ == TerrainToolKind::Splines || kind_ == TerrainToolKind::ScriptBrush ||
        BrushKind() == TerrainBrushKind::Region) {
        return;
    }

    if (kind_ == TerrainToolKind::Ramp) {
        StepRampWidth(*values, step);
        return;
    }

    if (!UsesBrush() || BrushKind() == TerrainBrushKind::Component) {
        const int32 next = math::Clamp(values->brushComponentSize + step,
                                       TerrainToolSettings::MinBrushComponentSize,
                                       TerrainToolSettings::MaxBrushComponentSize);
        if (next != values->brushComponentSize && document_->SetBrushComponentSize(next)) {
            RefreshBrush();
        }

        return;
    }

    TerrainSculptValues sculpt = ToolValues(*values);
    sculpt.brushRadius =
        TerrainBrushSizing::Radius(sculpt.brushRadius, step > 0, preferences_->BrushSizeUiMax());
    SetBrushValues(*values, sculpt, BrushSizeTitle);
}

void TerrainEditMode::StepBrushFalloff(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || !UsesBrushFalloff()) {
        return;
    }

    TerrainSculptValues sculpt = ToolValues(*values);
    sculpt.brushFalloff = TerrainBrushSizing::Falloff(sculpt.brushFalloff, step > 0);
    SetBrushValues(*values, sculpt, BrushFalloffTitle);
}

void TerrainEditMode::StepBrushStrength(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || !UsesBrushStrength()) {
        return;
    }

    TerrainSculptValues sculpt = ToolValues(*values);
    sculpt.strength = TerrainBrushSizing::Strength(sculpt.strength, step > 0);
    SetBrushValues(*values, sculpt, BrushStrengthTitle);
}

void TerrainEditMode::StepBrushRotation(int32 step) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values || step == 0 || !CanRotateBrush()) {
        return;
    }

    TerrainBrushImageValues image = values->brushImage;
    image.rotation = TerrainBrushSizing::Rotation(image.rotation, step > 0);
    if (!(image == values->brushImage) && document_->SetBrushImage(image, BrushRotationTitle)) {
        RefreshBrush();
    }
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
    // 붓이 없는 도구다.
    if (kind_ == TerrainToolKind::New || kind_ == TerrainToolKind::Ramp ||
        kind_ == TerrainToolKind::Mirror || kind_ == TerrainToolKind::Splines ||
        kind_ == TerrainToolKind::ScriptBrush) {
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
    } else if (kind_ == TerrainToolKind::CopyPaste && !HasSelectedRegion()) {
        // 영역이 없으면 복사할 때 맞출 component를 보인다(UE).
        shown.showComponents = true;
    } else if (values != nullptr && kind_ != TerrainToolKind::Visibility) {
        // 구멍을 내는 동안에는 영역을 보이지 않는다(UE).
        shown = {.showRegion = true,
                 .useMask = values->sculpt.usesRegion,
                 .invertMask = values->sculpt.invertsRegion};
    }

    display->SetToolDisplay(shown);
}

void TerrainEditMode::ClearBrush() noexcept {
    isRoundShown_ = false;
    brushKeys_.Clear();
    brushComponents_.Clear();
    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->ClearBrush();
    }
}

void TerrainEditMode::RefreshBrush() noexcept {
    if (UsesBrush()) {
        RefreshToolBrush();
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

void TerrainEditMode::RefreshToolBrush() noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    if (!values) {
        ClearBrush();
        return;
    }

    // 영역 설정은 붓이 지형 밖에 있어도 바로 보인다.
    ShowToolDisplay(&*values);
    if (BrushKind() == TerrainBrushKind::Region) {
        ClearBrush(); // 상자가 붓이다
        return;
    }

    TerrainWorldDisplay* display = target_->Display();
    const Optional<TerrainToolHit> hit = hover_ && display != nullptr && modes_.CanEdit()
                                             ? target_->HitSurface(*hover_)
                                             : Optional<TerrainToolHit>();
    if (!hit || !(target_->VertexSpacing() > 0.0)) {
        ClearBrush();
        return;
    }

    NoteFlattenHover(*hit);
    if (auto shown = ShowToolBrush(*hit, *values); !shown) {
        Log::Error(LogTerrainEditor, "The terrain brush could not be shown: {Error}",
                   ErrorCodeName(shown.Error()));
        ClearBrush();
    }
}

Result<void> TerrainEditMode::ShowToolBrush(const TerrainToolHit& hit,
                                            const TerrainToolPreferences::Values& values) noexcept {
    bool canPaint = Block() == TerrainEditBlock::None;
    if (canPaint) {
        const Result<TerrainEditBlock> place = PlaceBlock(hit, values);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        canPaint = place.Value() == TerrainEditBlock::None;
    }

    if (BrushKind() == TerrainBrushKind::Component) {
        auto found = FindBrushKeys(hit, values.brushComponentSize);
        return found ? ShowBrushKeys(canPaint, &values) : Move(found);
    }

    if (canPaint) {
        const Result<bool> paintable = HasPaintable(hit, values);
        if (!paintable) {
            return Result<void>::Failure(paintable.Error());
        }

        canPaint = paintable.Value();
    }

    return ShowRoundBrush(hit, values, canPaint);
}

Result<void> TerrainEditMode::ShowRoundBrush(const TerrainToolHit& hit,
                                             const TerrainToolPreferences::Values& values,
                                             bool canPaint) noexcept {
    const TerrainSculptValues sculpt = ToolValues(values);
    const double radius = static_cast<double>(sculpt.brushRadius) / target_->VertexSpacing();
    TerrainBrushDisplay shown;
    shown.center = Vec2(static_cast<float>(hit.position.x), static_cast<float>(hit.position.y));
    shown.radius = static_cast<float>(radius);
    shown.falloff = sculpt.brushFalloff;
    shown.shape = sculpt.brushShape;
    shown.canPaint = canPaint;
    const TerrainStrokeBrush brush = MakeBrush(values);
    if (brush.kind == TerrainBrushKind::Alpha) {
        shown.falloff = 0.0f;
    } else if (brush.kind == TerrainBrushKind::Pattern) {
        shown.shape = TerrainBrushShape::Smooth;
    }

    if (brush.image) {
        const Optional<TerrainBrushSpace> space =
            TerrainBrushSpace::Of(*target_->Subsystem(), target_->TerrainGuid());
        if (!space) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto placed = brush.PlaceImage(hit.position, shown.radius, *space);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        shown.image = brush.image;
        shown.placement = placed.Value();
    }

    auto set = target_->Display()->SetBrush(target_->TerrainGuid(), shown);
    isRoundShown_ = set.IsOk();
    return set;
}

Result<void> TerrainEditMode::ShowBrush(const TerrainTool& tool,
                                        const TerrainToolHit& hit) noexcept {
    if (auto found = FindBrushKeys(hit, BrushSize()); !found) {
        return found;
    }

    if (tool.ShowsBrushComponents()) {
        return ShowBrushKeys(true, nullptr);
    }

    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->ClearBrush();
    }

    return Result<void>::Success();
}

Result<void> TerrainEditMode::FindBrushKeys(const TerrainToolHit& hit, int32 size) noexcept {
    const IntRect rect =
        TerrainComponentBrushKeys(hit.position, target_->ComponentSizeQuads(), size);
    brushKeys_.Clear();
    for (int32 y = rect.min.y; y < rect.max.y; ++y) {
        for (int32 x = rect.min.x; x < rect.max.x; ++x) {
            if (auto added = brushKeys_.TryPushBack(IntVec2(x, y)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainEditMode::ShowBrushKeys(bool canPaint,
                                            const TerrainToolPreferences::Values* values) noexcept {
    TerrainWorldDisplay* display = target_->Display();
    if (display == nullptr) {
        return Result<void>::Success();
    }

    if (auto found = target_->ComponentsAt(brushKeys_.View(), brushComponents_); !found) {
        return found;
    }

    if (canPaint && values != nullptr && !brushComponents_.IsEmpty()) {
        if (auto kept = KeepPaintable(*values, brushComponents_); !kept) {
            return kept;
        }

        if (brushComponents_.IsEmpty()) {
            canPaint = false;
            if (auto found = target_->ComponentsAt(brushKeys_.View(), brushComponents_); !found) {
                return found;
            }
        }
    }

    return display->SetComponentBrush(target_->TerrainGuid(), brushComponents_.View(), canPaint);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
