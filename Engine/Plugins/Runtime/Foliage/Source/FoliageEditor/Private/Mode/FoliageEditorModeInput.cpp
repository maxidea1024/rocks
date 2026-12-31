// 식생 모드의 입력과 그리기.
#include "FoliageEditorMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "FoliageBrushDrawing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Input/InputTypes.h>

namespace rocks {

namespace {

Optional<Ray<double>> FoliageModeRay(const editor::EditorViewportView& view,
                                     const Vec2d& pixel) noexcept {
    const Optional<editor::EditorViewportProjection> projection =
        editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    return projection ? Optional<Ray<double>>(projection->PixelToRay(pixel))
                      : Optional<Ray<double>>();
}

} // namespace

FoliageToolInput FoliageEditorMode::InputOf(const editor::EditorViewportModifiers& held,
                                            float pressure) const noexcept {
    return {.isShift = held.shift,
            .isControl = held.control,
            .placesOne = isPlacingKeyDown_,
            .pressure = pressure};
}

// --- 누름

bool FoliageEditorMode::OnPress(editor::EditorViewportView& view,
                                const editor::EditorViewportPointer& pointer) noexcept {
    const Optional<Ray<double>> ray = FoliageModeRay(view, pointer.pixel);
    const bool isTool = pointer.button == editor::EditorViewportButton::Left &&
                        !pointer.modifiers.alt && ray && modes_.CanEdit();
    if (!isTool) {
        // 카메라를 끄는 동안 붓은 낡은 자리에 남는다.
        ForgetPointer();
        view.RequestRedraw();
        return false;
    }

    pointerView_ = &view;
    pointer_ = pointer.pixel;
    ray_ = ray;
    // 설정 화면에서 그사이 바꿨을 수 있다.
    session_->SetControlType(preferences_->ControlType());
    const bool isTaken = session_->Press(*ray, InputOf(pointer.modifiers, pointer.pressure));
    RefreshBrush();
    view.RequestRedraw();
    return isTaken;
}

void FoliageEditorMode::OnDrag(editor::EditorViewportView& view,
                               const editor::EditorViewportPointer& pointer) noexcept {
    const Optional<Ray<double>> ray = FoliageModeRay(view, pointer.pixel);
    if (!ray) {
        return;
    }

    pointerView_ = &view;
    pointer_ = pointer.pixel;
    ray_ = ray;
    session_->Drag(*ray, InputOf(pointer.modifiers, pointer.pressure));
    // 찍기와 붓의 자리는 다음 Tick이 한 번에 한다.
    view.RequestRedraw();
}

void FoliageEditorMode::OnRelease(editor::EditorViewportView& view,
                                  const editor::EditorViewportPointer& pointer) noexcept {
    session_->EndPress();
    // viewport 밖에서 놓으면 떠났다는 hover가 따로 오지 않는다.
    const IntVec2 size = view.PixelSize();
    const Vec2d& pixel = pointer.pixel;
    if (pixel.x < 0.0 || pixel.y < 0.0 || pixel.x >= size.x || pixel.y >= size.y) {
        ForgetPointer();
    } else {
        pointer_ = pixel;
        ray_ = FoliageModeRay(view, pixel);
        RefreshBrush();
    }

    view.RequestRedraw();
}

void FoliageEditorMode::OnPressLost(editor::EditorViewportView& view) noexcept {
    session_->EndPress();
    ForgetPointer();
    view.RequestRedraw();
}

bool FoliageEditorMode::OnWheel(editor::EditorViewportView& view,
                                const editor::EditorViewportPointer& pointer,
                                float notches) noexcept {
    if (!pointer.modifiers.control || !modes_.CanEdit() || !UsesBrushValues()) {
        return false;
    }

    StepBrushSize(notches);
    view.RequestRedraw();
    return true;
}

// --- 키

bool FoliageEditorMode::OnKey(editor::EditorViewportView& view,
                              const editor::EditorViewportKey& key) noexcept {
    if (key.key == input::Key::I && isPlacingKeyDown_ && !key.down) {
        isPlacingKeyDown_ = false;
        session_->SetHeld(InputOf(key.modifiers));
        view.RequestRedraw();
        return true;
    }

    if (!key.down) {
        return false;
    }

    if (key.key == input::Key::Escape) {
        const bool isTaken = session_->Cancel();
        if (isTaken) {
            RefreshBrush();
            view.RequestRedraw();
        }

        return isTaken;
    }

    if (key.key == input::Key::I) {
        // Ctrl은 막지 않는다. Ctrl을 눌러야 칠하는 설정에서는 둘을 함께 누른다.
        if (session_->Tool() != FoliageToolKind::Paint || key.modifiers.alt) {
            return false;
        }

        isPlacingKeyDown_ = true;
        session_->SetHeld(InputOf(key.modifiers));
        view.RequestRedraw();
        return true;
    }

    return !key.modifiers.control && !key.modifiers.alt && KeySelection(view, key);
}

bool FoliageEditorMode::KeySelection(editor::EditorViewportView& view,
                                     const editor::EditorViewportKey& key) noexcept {
    if (!IsFoliageSelectionTool(session_->Tool()) || key.modifiers.shift) {
        return false;
    }

    if (key.key == input::Key::F) {
        return FrameSelection(view);
    }

    if (key.key != input::Key::End || !modes_.CanEdit() ||
        !session_->Actions().HasPresentSelection()) {
        return false;
    }

    if (!key.repeat) {
        session_->Actions().SnapSelected();
    }

    return true;
}

bool FoliageEditorMode::FrameSelection(editor::EditorViewportView& view) noexcept {
    const FoliageSelectionExtent& extent = session_->Gizmo().Extent();
    if (extent.count == 0) {
        return false;
    }

    // 원점의 상자에 식생의 크기를 더한다. 크기를 모르면 1 m로 본다.
    constexpr double UnknownRadius = 100.0;
    const double radius = extent.plantRadius > 0.0 ? extent.plantRadius : UnknownRadius;
    const Vec3d half = (extent.high - extent.low) * 0.5 + Vec3d(radius, radius, radius);
    if (auto framed = view.FrameBox(extent.Center(), half); !framed) {
        Log::Warning(LogFoliageEditor, "The selected foliage could not be framed: {Error}",
                     ErrorCodeName(framed.Error()));
    }

    return true;
}

// --- 화면에서 집기

bool FoliageEditorMode::OnMarquee(editor::EditorViewportView& view,
                                  const editor::EditorViewportMarquee& marquee) noexcept {
    (void)view;
    (void)marquee;
    // 여러 식생은 Lasso로 고른다. 받지 않으면 레벨의 상자 고르기가 돈다.
    return true;
}

bool FoliageEditorMode::OnPicked(editor::EditorViewportView& view,
                                 const editor::EditorViewportClick& click,
                                 const editor::EditorPickedItem& item) noexcept {
    if (click.button != editor::EditorViewportButton::Left) {
        return false;
    }

    // Alt는 카메라의 것이다. 결과는 몇 프레임 뒤에 오므로 그사이 Tryout이 시작했을 수 있다.
    if (!click.pointer.modifiers.alt && modes_.CanEdit()) {
        askOrigin_ = &view;
        session_->Pick(item.component, item.instance, InputOf(click.pointer.modifiers));
        askOrigin_ = nullptr;
        view.RequestRedraw();
    }

    return true;
}

// --- 되풀이와 그리기

void FoliageEditorMode::OnHover(editor::EditorViewportView& view,
                                const Optional<editor::EditorViewportPointer>& pointer) noexcept {
    const bool wasShown = brush_.HasValue();
    if (pointer) {
        pointerView_ = &view;
        pointer_ = pointer->pixel;
        ray_ = FoliageModeRay(view, pointer->pixel);
        session_->SetHeld(InputOf(pointer->modifiers));
        RefreshBrush();
    } else {
        ForgetPointer();
    }

    if (wasShown || brush_) {
        view.RequestRedraw();
    }
}

void FoliageEditorMode::ForgetPointer() noexcept {
    pointerView_ = nullptr;
    pointer_ = {};
    ray_ = {};
    brush_ = {};
}

void FoliageEditorMode::RefreshBrush() noexcept {
    brush_ = ray_ && modes_.CanEdit() ? session_->FindBrush(*ray_) : Optional<FoliageSurfaceHit>();
}

bool FoliageEditorMode::NeedsTick() const noexcept {
    return session_->NeedsTick();
}

void FoliageEditorMode::Tick(editor::EditorViewportView& view, double seconds) noexcept {
    (void)seconds;
    if (!modes_.CanEdit()) {
        session_->Suspend();
    }

    session_->Tick(InputOf(view.HeldModifiers()));
    if (const uint64 types = session_->Types().Revision(); types != shownTypes_) {
        shownTypes_ = types;
        modes_.RequestUpdate();
    }

    RefreshBrush();
    view.RequestRedraw();
}

Result<void> FoliageEditorMode::AppendElements(const editor::EditorViewportView& view,
                                               editor::SceneViewElements& elements) noexcept {
    // 누르지 않고 카메라가 움직였으면(휠, 보기 맞춤) 붓이 앞 자리에 남아 있다.
    if (pointerView_ == &view && pointer_ && ray_) {
        const Optional<Ray<double>> ray = FoliageModeRay(view, *pointer_);
        if (ray && (!(ray->origin == ray_->origin) || !(ray->direction == ray_->direction))) {
            ray_ = ray;
            RefreshBrush();
        }
    }

    if (!brush_ || !modes_.CanEdit() || session_->Gizmo().IsDragging()) {
        return Result<void>::Success();
    }

    return AppendFoliageBrush({.center = brush_->position,
                               .normal = brush_->normal,
                               .radius = session_->ShownBrushRadius(),
                               .isSingle = session_->IsPlacingOne(),
                               .opacity = preferences_->BrushOpacity()},
                              elements);
}

// --- 편집기의 동작을 고르는 답

bool FoliageEditorMode::UsesTransformGizmo() const noexcept {
    return false;
}

editor::EditorViewportGizmoTarget* FoliageEditorMode::GizmoTarget() noexcept {
    // Lasso로 고르는 동안 고른 것이 바뀌며 gizmo가 붓 밑으로 온다.
    return modes_.CanEdit() && IsFoliageSelectionTool(session_->Tool()) && !session_->IsPressed()
               ? &session_->Gizmo()
               : nullptr;
}

bool FoliageEditorMode::AllowsSelection(ObjectHandle actor) const noexcept {
    (void)actor;
    return false;
}

editor::EditorModeEditState
FoliageEditorMode::EditCommandState(editor::EditorModeEdit edit) const noexcept {
    const bool isDelete = edit == editor::EditorModeEdit::Delete && modes_.CanEdit() &&
                          IsFoliageSelectionTool(session_->Tool()) &&
                          !session_->Selection().IsEmpty();
    return isDelete ? editor::EditorModeEditState::Process : editor::EditorModeEditState::Halt;
}

void FoliageEditorMode::RunEditCommand(editor::EditorModeEdit edit,
                                       const ui::Element& from) noexcept {
    (void)from;
    if (edit == editor::EditorModeEdit::Delete) {
        Run(FoliageToolCommand::RemoveSelected);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
