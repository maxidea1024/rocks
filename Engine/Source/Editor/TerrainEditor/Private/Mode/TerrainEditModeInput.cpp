// 지형 편집 모드의 입력과 그리기(Docs/Design/Terrain 7.9.4절, 8.9.3–8.9.7절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEditing.h"
#include "../Tools/Spline/TerrainSplineDrag.h"
#include "../Tools/Spline/TerrainSplineEditing.h"

#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

namespace {

Optional<editor::EditorViewportProjection>
TerrainModeProjection(const editor::EditorViewportView& view) noexcept {
    return editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

TerrainBrushModifiers TerrainModeModifiers(const editor::EditorViewportModifiers& held,
                                           float pressure) noexcept {
    return {.isShift = held.shift, .isControl = held.control, .pressure = pressure};
}

} // namespace

// --- 누름

bool TerrainEditMode::AcceptsControl(bool control) const noexcept {
    switch (preferences_->ControlType()) {
    case TerrainEditorControlType::RequireCtrl:
        return control;
    case TerrainEditorControlType::RequireNoCtrl:
        return !control;
    case TerrainEditorControlType::IgnoreCtrl:
        break;
    }

    return true;
}

bool TerrainEditMode::OnPress(editor::EditorViewportView& view,
                              const editor::EditorViewportPointer& pointer) noexcept {
    isPointerInside_ = true;
    // 놓임을 받지 못한 알파 끌기나 다른 포인터의 것이 열려 있으면 이 누름이 편집을 시작하지 못한다.
    (void)editLayers_->EndAlpha();
    if (PressSizing(view, pointer)) {
        return true;
    }

    if (PressFlattenPick(view, pointer)) {
        view.RequestRedraw();
        return true;
    }

    if (kind_ == TerrainToolKind::Splines) {
        return PressSpline(view, pointer);
    }

    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    const bool isTool = pointer.button == editor::EditorViewportButton::Left &&
                        !pointer.modifiers.alt && AcceptsControl(pointer.modifiers.control);
    if (!projection || !isTool) {
        // 카메라를 끄는 동안 붓은 낡은 자리에 남는다.
        ForgetHover();
        ClearBrush();
        view.RequestRedraw();
        return false;
    }

    RefreshStale();
    if (kind_ == TerrainToolKind::Resize || kind_ == TerrainToolKind::ImportExport) {
        return false; // 패널과 gizmo만 쓴다. 누름은 선택으로 간다(UE)
    }

    if (kind_ == TerrainToolKind::ScriptBrush) {
        return PressScriptBrush(*projection, pointer.pixel);
    }

    const TerrainEditBlock block = Block();
    if (block != TerrainEditBlock::None && !IsTerrainToolBlock(block)) {
        return false;
    }

    if (kind_ == TerrainToolKind::New) {
        if (!new_->Press(*projection, pointer.pixel)) {
            return false;
        }

        press_ = Press::Border;
        view.RequestRedraw();
        return true;
    }

    // 자리가 없어도 누름을 먹는다. 넘기면 선택까지 가서 고른 Actor가 바뀐다.
    press_ = Press::Ignored;
    if (kind_ == TerrainToolKind::Mirror) {
        return true; // gizmo와 단추, Enter만 쓴다
    }

    const Ray<double> ray = projection->PixelToRay(pointer.pixel);
    if (block != TerrainEditBlock::None) {
        // Sculpt 탭의 도구는 지형을 누른 때만 까닭을 알린다(UE).
        if (ActiveTool() != nullptr || target_->HitSurface(ray)) {
            press_ = Press::Blocked;
            blocked_ = block;
        }

        return true;
    }

    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    hover_ = ray;
    brushPressure_ = pointer.pressure;
    TrackDirection(view);
    if (kind_ == TerrainToolKind::Ramp) {
        BeginRamp(*projection, pointer.pixel);
    } else if (TerrainTool* tool = ActiveTool(); tool == nullptr) {
        BeginBrush(ray, TerrainModeModifiers(pointer.modifiers, brushPressure_));
    } else if (const Optional<TerrainToolHit> hit = tool->Locate(*target_, ray);
               hit && stroke_->Begin(*tool, *hit, BrushSize())) {
        press_ = Press::Stroke;
    }

    RefreshBrush();
    view.RequestRedraw();
    return true;
}

void TerrainEditMode::OnDrag(editor::EditorViewportView& view,
                             const editor::EditorViewportPointer& pointer) noexcept {
    if (IsPressStopped()) {
        FinishPress();
    }

    if (press_ == Press::Sizing) {
        // 붓은 누른 자리에 남는다(UE).
        DragSizing(pointer.pixel);
        RefreshBrush();
        view.RequestRedraw();
        return;
    }

    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    if (!projection) {
        return;
    }

    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    hover_ = projection->PixelToRay(pointer.pixel);
    brushPressure_ = pointer.pressure;
    TrackDirection(view);
    if (press_ == Press::Stroke) {
        stroke_->AddRay(*hover_);
    } else if (press_ == Press::Brush) {
        brush_->AddRay(*hover_, TerrainModeModifiers(pointer.modifiers, brushPressure_));
        if (!NeedsTick()) {
            RefreshBrush(); // 다음 Tick이 없다(지형을 벗어났다)
        }
    } else if (press_ == Press::Border) {
        new_->Drag(*projection, pointer.pixel);
    } else if (press_ == Press::Ramp) {
        ramp_->Drag(*projection, pointer.pixel);
        modes_.RequestUpdate();
    } else if (press_ == Press::Spline) {
        splineDrag_->DragTangent(pointer.pixel);
    } else {
        RefreshBrush();
    }

    view.RequestRedraw();
}

void TerrainEditMode::OnRelease(editor::EditorViewportView& view,
                                const editor::EditorViewportPointer& pointer) noexcept {
    // 끌기와 같은 길로 마지막 자리까지 적용한다. 붓은 같은 자리에 또 적용할 수 있으므로 움직인
    // 때만 준다.
    const bool hasMoved = !hoverPixel_ || !(*hoverPixel_ == pointer.pixel);
    if (press_ == Press::Stroke || press_ == Press::Border || press_ == Press::Ramp ||
        press_ == Press::Spline || (press_ == Press::Brush && hasMoved)) {
        OnDrag(view, pointer);
    }

    if (press_ == Press::Sizing) {
        DragSizing(pointer.pixel);
        // 붓이 포인터가 있는 자리로 돌아간다.
        hoverPixel_ = pointer.pixel;
    }

    if (press_ == Press::Blocked) {
        prompter_->ShowBlocked(view, services_->shaper, blocked_);
    }

    FinishPress();
    press_ = Press::None;
    // viewport 밖에서 놓으면 떠났다는 hover가 따로 오지 않는다.
    const Vec2d size(view.PixelSize().x, view.PixelSize().y);
    const Vec2d& pixel = pointer.pixel;
    if (pixel.x < 0.0 || pixel.y < 0.0 || pixel.x >= size.x || pixel.y >= size.y) {
        ForgetHover();
    }

    RefreshHover(view);
    RefreshBrush();
    view.RequestRedraw();
}

void TerrainEditMode::OnPressLost(editor::EditorViewportView& view) noexcept {
    FinishPress();
    press_ = Press::None;
    view.RequestRedraw();
}

void TerrainEditMode::FinishPress() noexcept {
    // 켜다가 실패했으면 없다.
    if (editLayers_ != nullptr) {
        (void)editLayers_->EndAlpha();
    }

    if (press_ == Press::None) {
        return;
    }

    // 확정하는 동안 오는 알림이 이 누름을 다시 끝내지 않게 먼저 바꾼다.
    const Press ending = press_;
    const bool isStopped = IsPressStopped();
    press_ = Press::Ignored;
    if (ending == Press::Stroke) {
        stroke_->End();
        // Delete가 지운 것은 다음 RefreshStale이 본다.
        if (kind_ == TerrainToolKind::Select) {
            ShowPicked(true);
        }
    } else if (ending == Press::Brush) {
        UpdateBrushValues();
        brush_->End(!isStopped);
    } else if (ending == Press::Sizing) {
        sizing_.Reset();
    } else if (ending == Press::Border) {
        new_->Release();
    } else if (ending == Press::Ramp) {
        ramp_->Release();
    } else if (ending == Press::Spline) {
        isStopped ? splineDrag_->Cancel() : splineDrag_->End();
    }
}

void TerrainEditMode::CancelPress() noexcept {
    const Press ending = press_;
    press_ = Press::Ignored;
    if (ending == Press::Stroke) {
        stroke_->Cancel();
    } else if (ending == Press::Brush) {
        brush_->Cancel();
    } else if (ending == Press::Sizing) {
        CancelSizing();
    } else if (ending == Press::Border) {
        new_->Cancel();
    } else if (ending == Press::Ramp) {
        ramp_->Cancel();
    } else if (ending == Press::Spline) {
        splineDrag_->Cancel();
    }
}

bool TerrainEditMode::OnKey(editor::EditorViewportView& view,
                            const editor::EditorViewportKey& key) noexcept {
    if (NoteAllowKey(key)) {
        view.RequestRedraw();
        return true;
    }

    if (!key.down) {
        return false;
    }

    bool isTaken = false;
    const bool isPlain = !key.modifiers.control && !key.modifiers.alt;
    const bool isRamp = kind_ == TerrainToolKind::Ramp;
    if (key.key == input::Key::Escape) {
        isTaken = CancelCurrent();
    } else if (isPlain && modes_.CanEdit() && (isRamp || kind_ == TerrainToolKind::Mirror)) {
        if (key.key == input::Key::Enter) {
            isTaken = true;
            if (!key.repeat) {
                isRamp ? ApplyRamp(view) : ApplyMirror(view);
            }
        } else if (isRamp && key.key == input::Key::End) {
            isTaken = SnapRampPoint();
        }
    } else if (kind_ == TerrainToolKind::Splines && modes_.CanEdit()) {
        isTaken = KeySpline(view, key);
    }

    if (isTaken) {
        view.RequestRedraw();
    }

    return isTaken;
}

bool TerrainEditMode::CancelCurrent() noexcept {
    if (IsDraggingLayerAlpha()) {
        editLayers_->CancelAlpha();
    } else if (press_ != Press::Spline && IsDraggingSpline()) {
        splineDrag_->Cancel(); // gizmo로 끄는 중이다
    } else if (IsChanging() || press_ == Press::Blocked) {
        CancelPress();
    } else if (pickedFlatten_) {
        EndFlattenPick(false);
    } else if (ramp_->IsDragging()) {
        ramp_->Cancel(); // gizmo로 끄는 중이다
    } else if (mirror_->IsDragging()) {
        mirror_->Cancel();
    } else if (region_->IsDragging()) {
        region_->Cancel();
    } else if (importGizmo_->IsDragging()) {
        importGizmo_->Cancel();
    } else if (!ramp_->Points().IsEmpty()) {
        ramp_->Clear();
    } else {
        return false;
    }

    RefreshBrush();
    modes_.RequestUpdate();
    return true;
}

// --- 자리와 표시

void TerrainEditMode::OnHover(editor::EditorViewportView& view,
                              const Optional<editor::EditorViewportPointer>& pointer) noexcept {
    const bool wasShown = IsBrushShown();
    hoverPixel_ = pointer ? Optional<Vec2d>(pointer->pixel) : Optional<Vec2d>();
    isPointerInside_ = pointer.HasValue();
    hoverView_ = &view;
    RefreshStale();
    RefreshHover(view);
    if (pointer) {
        TrackDirection(view);
    } else {
        direction_.ForgetPosition();
    }

    RefreshBrush();
    if (wasShown || IsBrushShown()) {
        view.RequestRedraw();
    }
}

void TerrainEditMode::ForgetHover() noexcept {
    hoverPixel_ = {};
    hover_ = {};
    hoverView_ = nullptr;
    direction_.ForgetPosition();
}

void TerrainEditMode::RefreshHover(const editor::EditorViewportView& view) noexcept {
    const Optional<editor::EditorViewportProjection> projection =
        hoverPixel_ ? TerrainModeProjection(view) : Optional<editor::EditorViewportProjection>();
    hover_ = projection ? Optional<Ray<double>>(projection->PixelToRay(*hoverPixel_))
                        : Optional<Ray<double>>();
}

void TerrainEditMode::RefreshStale() noexcept {
    if (!isStale_ || IsChanging()) {
        return;
    }

    // undo나 다른 편집이 남긴 병합을 먼저 한다. 더할 수 있는 칸이 병합된 높이를 읽는다. 병합이
    // 알림을 보내므로 마커는 그 뒤에 끈다.
    if (TerrainEditorMerge* merge = target_->Merge(); merge != nullptr) {
        merge->Tick();
    }

    isStale_ = false;
    RefreshTarget();
    RefreshSplines();
    // undo와 redo, 지운 것을 Inspector가 따른다.
    ShowPicked(false);
    RefreshImport();
    // 패널이 바뀐 대상과 고른 수를 다시 읽는다.
    modes_.RequestUpdate();
}

bool TerrainEditMode::NeedsTick() const noexcept {
    if (reader_.IsReading() || weights_.IsBusy() || writer_.IsWriting() || regionFile_.IsBusy()) {
        return true;
    }

    if (HasChangedPackages() || HasChangedPreviews() || HasChangedScriptBrushes() ||
        stopsSplineDrag_) {
        return true;
    }

    if (press_ == Press::Stroke) {
        return stroke_->HasPending();
    }

    if (press_ == Press::Brush) {
        return brush_->HasPending() || (appliesWithoutMoving_ && brush_->IsActive());
    }

    if (pickedFlatten_ && !CanPickFlattenHeight()) {
        return true;
    }

    return isStale_ && !IsChanging();
}

void TerrainEditMode::Tick(editor::EditorViewportView& view, double seconds) noexcept {
    if (pickedFlatten_ && !CanPickFlattenHeight()) {
        EndFlattenPick(false);
    }

    if (stopsSplineDrag_) {
        stopsSplineDrag_ = false;
        splineDrag_->Cancel();
    }

    if (IsPressStopped()) {
        FinishPress();
    } else if (press_ == Press::Stroke) {
        stroke_->Apply();
    } else if (press_ == Press::Brush) {
        UpdateBrushValues();
        brush_->Tick(seconds, appliesWithoutMoving_,
                     TerrainModeModifiers(view.HeldModifiers(), brushPressure_));
    }

    if (HasChangedPreviews()) {
        shownPreviews_ = !shownPreviews_;
        modes_.RequestUpdate();
    }

    if (HasChangedScriptBrushes()) {
        NoteScriptBrushes();
    }

    UpdateImport();
    if (writer_.Update()) {
        NoteExported();
    }

    UpdateRegionFile();
    const bool wasStale = isStale_;
    RefreshStale();
    // 포인터는 다른 viewport에 있을 수 있다. 그때 ray는 그 viewport가 그릴 때 맞춘다.
    if (hoverView_ == &view) {
        RefreshHover(view);
    }

    RefreshBrush();
    view.RequestRedraw();
    if (wasStale && hoverView_ != nullptr && hoverView_ != &view) {
        // 붓이 다른 viewport에 보인다.
        modes_.RequestUpdate();
    }
}

Result<void> TerrainEditMode::AppendElements(const editor::EditorViewportView& view,
                                             editor::SceneViewElements& elements) noexcept {
    if (!modes_.CanEdit()) {
        return Result<void>::Success();
    }

    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    if (!projection) {
        return Result<void>::Success();
    }

    // 누르지 않고 카메라가 움직였으면(휠, 보기 맞춤) 붓이 앞 자리에 남아 있다. 다음 Tick이 다시
    // 찾는다.
    if (hoverView_ == &view && hoverPixel_ && hover_ && press_ == Press::None) {
        const Ray<double> ray = projection->PixelToRay(*hoverPixel_);
        if (!(ray.origin == hover_->origin) || !(ray.direction == hover_->direction)) {
            hover_ = ray;
            MarkStale();
        }
    }

    if (kind_ == TerrainToolKind::New) {
        return new_->AppendElements(*projection, IsStreamingLevel(), elements);
    }

    if (kind_ == TerrainToolKind::Flatten) {
        return AppendFlattenPreview(elements);
    }

    if (kind_ == TerrainToolKind::Ramp) {
        return AppendRamp(elements);
    }

    if (kind_ == TerrainToolKind::Mirror) {
        return mirror_->AppendElements(elements);
    }

    if (kind_ == TerrainToolKind::Splines) {
        return AppendSplines(view, *projection, elements);
    }

    if (kind_ == TerrainToolKind::CopyPaste) {
        return region_->AppendElements(clip_.Get(), elements);
    }

    if (kind_ == TerrainToolKind::ImportExport) {
        const Optional<TerrainFileSize> size = ImportSize();
        return size ? importGizmo_->AppendElements(*size, elements) : Result<void>::Success();
    }

    // 붓 도구의 붓은 지형 표시가 그린다.
    TerrainTool* tool = ActiveTool();
    return tool == nullptr || brushKeys_.IsEmpty()
               ? Result<void>::Success()
               : tool->AppendElements(*target_, brushKeys_.View(), elements);
}

// --- 편집기의 동작을 고르는 답

Optional<input::MouseCursor>
TerrainEditMode::Cursor(const editor::EditorViewportView& view,
                        const editor::EditorViewportPointer& pointer) const noexcept {
    if (pickedFlatten_ && CanPickFlattenHeight()) {
        return input::MouseCursor::EyeDropper;
    }

    if (!modes_.CanEdit()) {
        return {};
    }

    if (kind_ == TerrainToolKind::Ramp) {
        return RampCursor(view, pointer.pixel);
    }

    const bool isSplines = kind_ == TerrainToolKind::Splines;
    if (kind_ != TerrainToolKind::New && !isSplines) {
        return {};
    }

    if (press_ == Press::Border || press_ == Press::Spline) {
        return input::MouseCursor::Hand;
    }

    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    if (isSplines) {
        return projection && FindSplineHandle(view, *projection, pointer.pixel)
                   ? Optional<input::MouseCursor>(input::MouseCursor::Hand)
                   : Optional<input::MouseCursor>();
    }

    if (!projection || new_->FindGrab(*projection, pointer.pixel).IsNone()) {
        return {};
    }

    return input::MouseCursor::Hand;
}

Optional<input::MouseCursor> TerrainEditMode::RampCursor(const editor::EditorViewportView& view,
                                                         const Vec2d& pixel) const noexcept {
    const Optional<editor::EditorViewportProjection> projection =
        ramp_->Points().IsEmpty() ? Optional<editor::EditorViewportProjection>()
                                  : TerrainModeProjection(view);
    const Optional<TerrainToolPreferences::Values> values =
        projection ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    return values && ramp_->FindPoint(*projection, pixel, values->sculpt.rampWidth)
               ? Optional<input::MouseCursor>(input::MouseCursor::Crosshair)
               : Optional<input::MouseCursor>();
}

bool TerrainEditMode::UsesTransformGizmo() const noexcept {
    // 함께 고른 지형까지 움직이지 않게 한다.
    return kind_ == TerrainToolKind::ScriptBrush && SelectsOnlyScriptBrushes();
}

editor::EditorViewportGizmoTarget* TerrainEditMode::GizmoTarget() noexcept {
    if (!modes_.CanEdit()) {
        return nullptr;
    }

    switch (kind_) {
    case TerrainToolKind::New:
        return new_.Get();
    case TerrainToolKind::Ramp:
        return ramp_.Get();
    case TerrainToolKind::Mirror:
        return mirror_.Get();
    case TerrainToolKind::CopyPaste:
        return region_.Get();
    case TerrainToolKind::ImportExport:
        return isExporting_ ? nullptr : importGizmo_.Get();
    case TerrainToolKind::Splines:
        return Block() == TerrainEditBlock::None ? splineDrag_.Get() : nullptr;
    default:
        return nullptr;
    }
}

bool TerrainEditMode::AllowsSelection(ObjectHandle actor) const noexcept {
    // Mirror의 누름은 아무것도 고르지 않고, Splines의 누름은 spline을 고른다(UE
    // IsSelectionAllowed).
    return kind_ != TerrainToolKind::Mirror && kind_ != TerrainToolKind::Splines &&
           (!(TerrainGuidOf(actor) == Guid{}) || IsScriptBrush(actor));
}

SharedPtr<const ui::CommandList> TerrainEditMode::Commands() const noexcept {
    return commands_;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
