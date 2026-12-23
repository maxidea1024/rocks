// 지형 편집 모드의 입력, 붓 표시, 그리기(Docs/Design/Terrain 7.9.4절).
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainComponentOps.h>

namespace rocks {

namespace {

Optional<editor::EditorViewportProjection>
TerrainModeProjection(const editor::EditorViewportView& view) noexcept {
    return editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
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
    const TerrainEditBlock block = Block();
    if (block != TerrainEditBlock::None && block != TerrainEditBlock::NoOwner) {
        return false;
    }

    TerrainTool* tool = ActiveTool();
    if (tool == nullptr) {
        if (!new_->Press(*projection, pointer.pixel)) {
            return false;
        }

        press_ = Press::Border;
        view.RequestRedraw();
        return true;
    }

    if (block == TerrainEditBlock::NoOwner) {
        press_ = Press::Blocked;
        return true;
    }

    // 자리가 없어도 누름을 먹는다. 넘기면 선택까지 가서 고른 Actor가 바뀐다.
    press_ = Press::Ignored;
    const Ray<double> ray = projection->PixelToRay(pointer.pixel);
    if (const Optional<TerrainToolHit> hit = tool->Locate(*target_, ray);
        hit && stroke_->Begin(*tool, *hit, BrushSize())) {
        press_ = Press::Stroke;
    }

    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    hover_ = ray;
    RefreshBrush();
    view.RequestRedraw();
    return true;
}

void TerrainEditMode::OnDrag(editor::EditorViewportView& view,
                             const editor::EditorViewportPointer& pointer) noexcept {
    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    if (!projection) {
        return;
    }

    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    hover_ = projection->PixelToRay(pointer.pixel);
    if (press_ != Press::None && press_ != Press::Blocked && Block() != TerrainEditBlock::None) {
        FinishPress();
    }

    if (press_ == Press::Stroke) {
        stroke_->AddRay(*hover_);
    } else if (press_ == Press::Border) {
        new_->Drag(*projection, pointer.pixel);
    } else {
        RefreshBrush();
    }

    view.RequestRedraw();
}

void TerrainEditMode::OnRelease(editor::EditorViewportView& view,
                                const editor::EditorViewportPointer& pointer) noexcept {
    // 끌기와 같은 길로 마지막 자리까지 적용한다.
    if (press_ == Press::Stroke || press_ == Press::Border) {
        OnDrag(view, pointer);
    }

    if (press_ == Press::Blocked) {
        prompter_->ShowBlocked(view, services_->shaper, TerrainEditBlock::NoOwner);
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
    if (press_ == Press::None) {
        return;
    }

    // 확정하는 동안 오는 알림이 이 누름을 다시 끝내지 않게 먼저 바꾼다.
    const Press ending = press_;
    press_ = Press::Ignored;
    if (ending == Press::Stroke) {
        stroke_->End();
        // Delete가 지운 것은 다음 RefreshStale이 본다.
        if (kind_ == TerrainToolKind::Select) {
            ShowSelectedComponents(true);
        }
    } else if (ending == Press::Border) {
        new_->Release();
    }
}

void TerrainEditMode::CancelPress() noexcept {
    const Press ending = press_;
    press_ = Press::Ignored;
    if (ending == Press::Stroke) {
        stroke_->Cancel();
    } else if (ending == Press::Border) {
        new_->Cancel();
    }
}

bool TerrainEditMode::OnKey(editor::EditorViewportView& view,
                            const editor::EditorViewportKey& key) noexcept {
    const bool isPressing =
        press_ == Press::Stroke || press_ == Press::Border || press_ == Press::Blocked;
    if (key.key != input::Key::Escape || !key.down || !isPressing) {
        return false;
    }

    CancelPress();
    RefreshBrush();
    view.RequestRedraw();
    return true;
}

// --- 자리와 표시

void TerrainEditMode::OnHover(editor::EditorViewportView& view,
                              const Optional<editor::EditorViewportPointer>& pointer) noexcept {
    const bool wasShown = !brushKeys_.IsEmpty();
    hoverPixel_ = pointer ? Optional<Vec2d>(pointer->pixel) : Optional<Vec2d>();
    hoverView_ = &view;
    RefreshStale();
    RefreshHover(view);
    RefreshBrush();
    if (wasShown || !brushKeys_.IsEmpty()) {
        view.RequestRedraw();
    }
}

void TerrainEditMode::ForgetHover() noexcept {
    hoverPixel_ = {};
    hover_ = {};
    hoverView_ = nullptr;
}

void TerrainEditMode::RefreshHover(const editor::EditorViewportView& view) noexcept {
    const Optional<editor::EditorViewportProjection> projection =
        hoverPixel_ ? TerrainModeProjection(view) : Optional<editor::EditorViewportProjection>();
    hover_ = projection ? Optional<Ray<double>>(projection->PixelToRay(*hoverPixel_))
                        : Optional<Ray<double>>();
}

void TerrainEditMode::ClearBrush() noexcept {
    brushKeys_.Clear();
    brushComponents_.Clear();
    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->ClearBrush();
    }
}

void TerrainEditMode::RefreshBrush() noexcept {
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

    return display->SetComponentBrush(target_->TerrainGuid(), brushComponents_.View());
}

void TerrainEditMode::RefreshStale() noexcept {
    if (!isStale_ || press_ == Press::Stroke || press_ == Press::Border) {
        return;
    }

    // undo나 다른 편집이 남긴 병합을 먼저 한다. 더할 수 있는 칸이 병합된 높이를 읽는다. 병합이
    // 알림을 보내므로 마커는 그 뒤에 끈다.
    if (TerrainEditorMerge* merge = target_->Merge(); merge != nullptr) {
        merge->Tick();
    }

    isStale_ = false;
    RefreshTarget();
    // undo와 redo, 지운 component를 Inspector가 따른다.
    ShowSelectedComponents(false);
    RefreshImport();
    // 패널이 바뀐 대상과 고른 수를 다시 읽는다.
    modes_.RequestUpdate();
}

bool TerrainEditMode::NeedsTick() const noexcept {
    if (reader_.IsReading()) {
        return true;
    }

    if (press_ == Press::Stroke) {
        return stroke_->HasPending();
    }

    return isStale_ && press_ != Press::Border;
}

void TerrainEditMode::Tick(editor::EditorViewportView& view, double seconds) noexcept {
    (void)seconds;
    if (press_ == Press::Stroke) {
        if (Block() != TerrainEditBlock::None) {
            FinishPress();
        } else {
            stroke_->Apply();
        }
    }

    UpdateImport();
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

    TerrainTool* tool = ActiveTool();
    if (tool == nullptr) {
        return new_->AppendElements(*projection, elements);
    }

    return brushKeys_.IsEmpty() ? Result<void>::Success()
                                : tool->AppendElements(*target_, brushKeys_.View(), elements);
}

// --- 편집기의 동작을 고르는 답

Optional<input::MouseCursor>
TerrainEditMode::Cursor(const editor::EditorViewportView& view,
                        const editor::EditorViewportPointer& pointer) const noexcept {
    if (kind_ != TerrainToolKind::New || !modes_.CanEdit()) {
        return {};
    }

    if (press_ == Press::Border) {
        return input::MouseCursor::Hand;
    }

    const Optional<editor::EditorViewportProjection> projection = TerrainModeProjection(view);
    if (!projection || new_->FindGrab(*projection, pointer.pixel).IsNone()) {
        return {};
    }

    return input::MouseCursor::Hand;
}

bool TerrainEditMode::UsesTransformGizmo() const noexcept {
    return false;
}

editor::EditorViewportGizmoTarget* TerrainEditMode::GizmoTarget() noexcept {
    return kind_ == TerrainToolKind::New && modes_.CanEdit() ? new_.Get() : nullptr;
}

bool TerrainEditMode::AllowsSelection(ObjectHandle actor) const noexcept {
    return !(TerrainGuidOf(actor) == Guid{});
}

editor::EditorModeEditState
TerrainEditMode::EditCommandState(editor::EditorModeEdit edit) const noexcept {
    return edit == editor::EditorModeEdit::Cut ? editor::EditorModeEditState::Halt
                                               : editor::EditorModeEditState::Skip;
}

SharedPtr<const ui::CommandList> TerrainEditMode::Commands() const noexcept {
    return commands_;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
