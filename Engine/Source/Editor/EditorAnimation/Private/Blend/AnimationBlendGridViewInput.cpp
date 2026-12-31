#include "../EditorAnimationLog.h"
#include "AnimationBlendGridSource.h"
#include "AnimationBlendGridTexts.h"
#include "AnimationBlendGridView.h"

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/ElementInput.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 격자 화면의 고르기와 끌기다(Docs/Design/AnimationBlend 10.5.2절).

namespace rocks::editor {

namespace animation_blend_grid_input {

constexpr uint8 DoubleClickCount = 2;

} // namespace animation_blend_grid_input

bool AnimationBlendGridView::SupportsKeyboardFocus() const noexcept {
    return !readOnly_;
}

bool AnimationBlendGridView::IsDragging() const noexcept {
    return gesture_ == Gesture::MoveSample || gesture_ == Gesture::MovePreview;
}

AnimationBlendGridHint AnimationBlendGridView::Hint() const noexcept {
    if (readOnly_) {
        return AnimationBlendGridHint::None;
    }

    if (gesture_ == Gesture::MoveSample) {
        return AnimationBlendGridHint::MoveSample;
    }

    if (gesture_ == Gesture::MovePreview) {
        return AnimationBlendGridHint::MovePreview;
    }

    if (hovered_.sample) {
        return AnimationBlendGridHint::Sample;
    }

    return preview_ ? AnimationBlendGridHint::Preview : AnimationBlendGridHint::Select;
}

void AnimationBlendGridView::Select(const Optional<uint32>& sample) noexcept {
    if (gesture_ != Gesture::None) {
        return;
    }

    Sync();
    ChangeSelection(IsSampleShown(sample) ? sample : Optional<uint32>{});
}

const Optional<uint32>& AnimationBlendGridView::Selected() const noexcept {
    return selected_;
}

void AnimationBlendGridView::ChangeSelection(const Optional<uint32>& sample) noexcept {
    if (sample == selected_) {
        return;
    }

    selected_ = sample;
    if (options_.showsNames) {
        // 고른 표본의 이름이 먼저라 이름을 다시 놓는다.
        ViewChanged();
    } else {
        InvalidatePaint();
    }

    StateChanged();
    onSelectionChanged_.ExecuteIfBound();
}

Optional<uint32> AnimationBlendGridView::FindSampleLocal(Vec2 local) const noexcept {
    Optional<uint32> found;
    float nearest = AnimationBlendGrabDistance;
    for (uint32 i = 0; i < samples_.Size(); ++i) {
        const float distance = Distance(samples_[i].center, local);
        // 같은 거리면 앞에 그린 것보다 뒤의 것이 위에 보인다.
        if (distance <= nearest) {
            nearest = distance;
            found = i;
        }
    }

    return found;
}

AnimationBlendGridView::Hovered AnimationBlendGridView::FindHovered(Vec2 local) const noexcept {
    Hovered found{.sample = FindSampleLocal(local)};
    found.isPreview = !found.sample && preview_ &&
                      Distance(PointCenter(*preview_), local) <= AnimationBlendGrabDistance;
    return found;
}

Optional<uint32> AnimationBlendGridView::FindSample(Vec2 position) const noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, position);
    return local ? FindSampleLocal(*local) : Optional<uint32>{};
}

Vec2d AnimationBlendGridView::PlacedValue(Vec2d value, bool snaps) const noexcept {
    for (uint32 axis = 0; axis < transform_.AxisCount(); ++axis) {
        double& at = axis == 0 ? value.x : value.y;
        at = PlaceAnimationBlendValue(axes_[axis], at, snaps);
    }

    return value;
}

Optional<Vec2d> AnimationBlendGridView::FindValue(Vec2 position, bool snaps) const noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, position);
    const Vec2 size = GetGeometry().size;
    if (!local || local->x < 0 || local->y < 0 || local->x >= size.x || local->y >= size.y ||
        !transform_.IsVisible() || (!transform_.IsUsable(0) && !transform_.IsUsable(1))) {
        return {};
    }

    return PlacedValue(transform_.ToValue(*local), snaps);
}

Optional<Vec2d> AnimationBlendGridView::PointerValue() const noexcept {
    if (isOver_ && pointerAt_) {
        if (const Optional<Vec2d> value = FindValue(*pointerAt_, false)) {
            return value;
        }
    }

    Vec2d center;
    bool hasUsable = false;
    for (uint32 axis = 0; axis < math::Min<usize>(axes_.Size(), AnimationBlendGridAxes); ++axis) {
        if (HasUsableAnimationBlendRange(axes_[axis])) {
            hasUsable = true;
            (axis == 0 ? center.x : center.y) = math::Lerp(
                static_cast<double>(axes_[axis].min), static_cast<double>(axes_[axis].max), 0.5);
        }
    }

    return hasUsable ? PlacedValue(center, false) : Optional<Vec2d>{};
}

void AnimationBlendGridView::SetHovered(const Hovered& hovered) noexcept {
    if (hovered == hovered_) {
        return;
    }

    const AnimationBlendGridHint hint = Hint();
    hovered_ = hovered;
    InvalidatePaint();
    if (Hint() != hint) {
        StateChanged();
    }

    if (readOnly_) {
        return;
    }

    // 툴팁을 다시 달아 열린 툴팁을 새 표본으로 바꾼다.
    if (auto reset = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !reset) {
        Log::Warning(LogEditorAnimation, "The blend grid tooltip could not be updated: {Error}",
                     ErrorCodeName(reset.Error()));
    }
}

void AnimationBlendGridView::SetPreviewByUser(Vec2d value) noexcept {
    if (preview_ && preview_->x == value.x && preview_->y == value.y) {
        return;
    }

    preview_ = value;
    PreviewChanged();
    onPreviewMoved_.ExecuteIfBound(value);
}

void AnimationBlendGridView::MovePreviewTo(Vec2 center) noexcept {
    const Vec2 size = GetGeometry().size;
    SetPreviewByUser(transform_.ToValue(
        {math::Clamp(center.x, 0.0f, size.x), math::Clamp(center.y, 0.0f, size.y)}));
}

bool AnimationBlendGridView::BeginSampleMove() noexcept {
    if (source_ == nullptr || !IsSampleShown(selected_) || !transform_.IsVisible() ||
        axes_.Size() > AnimationBlendGridAxes ||
        (!transform_.IsUsable(0) && !transform_.IsUsable(1)) ||
        !source_->BeginEdit(AnimationBlendMoveSampleText)) {
        return false;
    }

    moveStart_ = samples_[*selected_].position;
    gesture_ = Gesture::MoveSample;
    ViewChanged();
    StateChanged();
    return true;
}

void AnimationBlendGridView::UpdateSampleMove(bool snaps) noexcept {
    snapsMove_ = snaps;
    const Vec2d value = PlacedValue(transform_.ToValue(dragAt_ + grabOffset_), snaps);
    auto moved = source_->MoveSample({.sample = *selected_,
                                      .position = Vec2(value),
                                      .movesX = transform_.IsUsable(0),
                                      .movesY = transform_.IsUsable(1)});
    // 다른 표본과 겹치는 자리는 흔한 일이다. 마지막으로 옮길 수 있던 자리에 머문다.
    if (!moved && moved.Error() != ErrorCode::AlreadyExists) {
        Log::Warning(LogEditorAnimation, "The blend sample could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
    }

    Sync();
}

void AnimationBlendGridView::EndGesture(bool apply) noexcept {
    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    if (ended == Gesture::MoveSample) {
        // 제자리에 놓으면 실행 취소에 빈 단계를 남기지 않는다.
        const bool moved =
            IsSampleShown(selected_) &&
            !IsSameAnimationBlendPosition(axes_.View(), moveStart_, samples_[*selected_].position);
        source_->EndEdit(apply && moved);
        Sync();
    } else if (ended == Gesture::MovePreview) {
        if (!apply) {
            SetPreviewByUser(previewStart_);
        }
    } else {
        return;
    }

    ViewChanged();
    StateChanged();
}

ui::PointerReply AnimationBlendGridView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, event.position);
    if (readOnly_ || !isInitialized_ || source_ == nullptr || !local) {
        return Element::OnPointerEvent(event);
    }

    // 누른 포인터만 그 누름을 잇고 끝낸다.
    if (isHeld_ && event.type != ui::PointerEventType::Wheel && !grip_.IsFrom(event)) {
        return {.handled = true};
    }

    const bool hasMoved = !(pointerAt_ == Optional<Vec2>(event.position));
    pointerAt_ = event.position;
    switch (event.type) {
    case ui::PointerEventType::Wheel:
        break;
    case ui::PointerEventType::Down:
        return OnPress(event, *local);
    case ui::PointerEventType::Move:
        return OnMove(event, *local, hasMoved);
    case ui::PointerEventType::Up:
        return OnRelease(event, *local);
    case ui::PointerEventType::Cancel:
        isHeld_ = false;
        EndGesture(false);
        break;
    }

    return Element::OnPointerEvent(event);
}

ui::PointerReply AnimationBlendGridView::OnPress(const ui::PointerEvent& event,
                                                 Vec2 local) noexcept {
    using namespace animation_blend_grid_input;
    // 이미 누르고 있으면 다른 단추는 무시한다. 끌기를 취소한 뒤에도 놓을 때까지 그렇다.
    if (isHeld_) {
        return {.handled = true};
    }

    if (event.button != input::MouseButton::Left && event.button != input::MouseButton::Right) {
        return Element::OnPointerEvent(event);
    }

    // 숫자 칸이 고른 표본이 바뀌기 전에 확정하게 초점을 먼저 받는다.
    ui::TakePointerFocus(*this, event.userId);
    Sync();
    grip_ = ui::PointerGrip::Of(event);
    heldButton_ = event.button;
    pointerUser_ = event.userId;
    pressAt_ = local;
    dragAt_ = local;
    grabOffset_ = {};
    if (event.button == input::MouseButton::Right) {
        isHeld_ = true;
        gesture_ = Gesture::PressRight;
        SetHovered({});
        return {.handled = true, .capture = true};
    }

    const Hovered hit = FindHovered(local);
    const bool movesPoint =
        preview_ && (ui::ModifiersOf(*this, event.userId).control || hit.isPreview);
    if (!movesPoint && event.clickCount == DoubleClickCount && onDoubleClick_.IsBound()) {
        ChangeSelection(hit.sample);
        // 처리기가 창을 열 수 있으므로 누름을 쥐지 않는다.
        onDoubleClick_.ExecuteIfBound(event, hit.sample);
        return {.handled = true};
    }

    isHeld_ = true;
    SetHovered({});
    if (movesPoint) {
        previewStart_ = *preview_;
        gesture_ = Gesture::MovePreview;
        // 점을 직접 잡으면 뛰지 않고, Ctrl이면 포인터로 온다.
        if (hit.isPreview) {
            grabOffset_ = PointCenter(*preview_) - local;
        } else {
            MovePreviewTo(local);
        }

        ViewChanged();
        StateChanged();
    } else {
        ChangeSelection(hit.sample);
        gesture_ = hit.sample ? Gesture::PressSample : Gesture::PressEmpty;
        if (IsSampleShown(hit.sample)) {
            grabOffset_ = samples_[*hit.sample].center - local;
        }
    }

    return {.handled = true, .capture = true};
}

ui::PointerReply AnimationBlendGridView::OnMove(const ui::PointerEvent& event, Vec2 local,
                                                bool hasMoved) noexcept {
    pointerUser_ = event.userId;
    const ui::ModifierKeys keys = ui::ModifiersOf(*this, event.userId);
    if (gesture_ == Gesture::None) {
        // 취소한 누름이다. 놓을 때까지 점을 옮기거나 다른 표본을 가리키지 않는다.
        if (isHeld_) {
            return {.handled = true};
        }

        isOver_ = true;
        if (keys.control && preview_ && transform_.IsVisible()) {
            SetHovered({});
            // 창은 다시 그릴 때마다 움직이지 않은 포인터의 사건도 보낸다.
            if (hasMoved) {
                MovePreviewTo(local);
            }

            return {.handled = true};
        }

        SetHovered(FindHovered(local));
        return Element::OnPointerEvent(event);
    }

    dragAt_ = local;
    if (gesture_ == Gesture::PressSample &&
        Distance(local, pressAt_) > AnimationBlendDragDistance && !BeginSampleMove()) {
        gesture_ = Gesture::PressEmpty;
    }

    if (gesture_ == Gesture::MoveSample) {
        UpdateSampleMove(keys.shift);
    } else if (gesture_ == Gesture::MovePreview) {
        MovePreviewTo(local + grabOffset_);
    }

    return {.handled = true};
}

ui::PointerReply AnimationBlendGridView::OnRelease(const ui::PointerEvent& event,
                                                   Vec2 local) noexcept {
    if (!isHeld_) {
        return Element::OnPointerEvent(event);
    }

    if (event.button != heldButton_) {
        return {.handled = true};
    }

    isHeld_ = false;
    if (gesture_ == Gesture::None) {
        SetHovered(FindHovered(local));
        return {.handled = true, .releaseCapture = true};
    }

    const bool hasMoved = !(local == dragAt_);
    dragAt_ = local;
    if (gesture_ == Gesture::PressRight) {
        gesture_ = Gesture::None;
        if (Distance(local, pressAt_) <= AnimationBlendDragDistance) {
            const Optional<uint32> sample = FindSampleLocal(pressAt_);
            if (sample) {
                ChangeSelection(sample);
            }

            onRightClick_.ExecuteIfBound(event, sample);
        }

        return {.handled = true, .releaseCapture = true};
    }

    if (gesture_ == Gesture::MoveSample) {
        UpdateSampleMove(ui::ModifiersOf(*this, event.userId).shift);
    } else if (gesture_ == Gesture::MovePreview && hasMoved) {
        MovePreviewTo(local + grabOffset_);
    }

    // 옮기는 사이 표본이 없어져 이미 끝났을 수도 있다.
    EndGesture(true);
    SetHovered(FindHovered(local));
    return {.handled = true, .releaseCapture = true};
}

void AnimationBlendGridView::OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                                                  uint32 pointer) noexcept {
    // 창이 포커스를 잃었다. 옮긴 만큼을 버리지 않는다.
    if (grip_.Is(source, user, pointer)) {
        isHeld_ = false;
        EndGesture(true);
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

void AnimationBlendGridView::OnMouseLeave(uint32 user) noexcept {
    isOver_ = false;
    SetHovered({});
    Element::OnMouseLeave(user);
}

ui::KeyReply AnimationBlendGridView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (readOnly_ || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const bool isEscape = key.input.key == input::Key::Escape;
    if (gesture_ != Gesture::None) {
        // 끄는 동안 다른 키는 받지 않는다(받은 것으로 해 밖의 단축키도 막는다).
        if (isEscape) {
            EndGesture(false);
        }

        return ui::KeyReply::Handled();
    }

    if (isEscape && selected_) {
        ChangeSelection({});
        return ui::KeyReply::Handled();
    }

    if (onKey_.IsBound() && onKey_.Execute(key)) {
        return ui::KeyReply::Handled();
    }

    // 기본 처리에 맡기면 화살표가 창의 단축키보다 먼저 초점을 옮긴다(UE도 Unhandled다).
    return ui::KeyReply::Unhandled();
}

// ---- 끌어 놓기와 메뉴 ----

bool AnimationBlendGridView::CanTakeDrop() const noexcept {
    return isInitialized_ && !readOnly_ && source_ != nullptr;
}

AnimationBlendDropSpot AnimationBlendGridView::SpotOf(const ui::DragEvent& event) const noexcept {
    return {.sample = FindSample(event.pointer.position),
            .value = FindValue(event.pointer.position, event.modifiers.shift)};
}

ui::DragOverReply AnimationBlendGridView::OnDragOver(const ui::DragEvent& event) noexcept {
    if (!CanTakeDrop() || !dropHandler_.over.IsBound()) {
        return Element::OnDragOver(event);
    }

    Sync();
    return dropHandler_.over.Execute(SpotOf(event), event);
}

bool AnimationBlendGridView::OnDrop(const ui::DragEvent& event) noexcept {
    if (!CanTakeDrop() || !dropHandler_.drop.IsBound()) {
        return Element::OnDrop(event);
    }

    Sync();
    return dropHandler_.drop.Execute(SpotOf(event), event);
}

void AnimationBlendGridView::OnDragLeave(const ui::DragEvent& event) noexcept {
    dropHandler_.leave.ExecuteIfBound(event);
    Element::OnDragLeave(event);
}

Result<void> AnimationBlendGridView::OpenMenu(Vec2 position, uint32 user) noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, position);
    if (!menu_ || !local) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return menu_->OpenAt(*local, user, ui::FocusCause::Pointer);
}

} // namespace rocks::editor
