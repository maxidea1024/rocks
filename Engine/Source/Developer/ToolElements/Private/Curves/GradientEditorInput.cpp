#include "CurveKeyDrag.h"
#include "GradientStopTable.h"

#include <ToolElements/Editing/ElementInput.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogGradientInput{"ToolElements.Curves"};

constexpr TextLiteral GradientMoveText =
    Loc("ToolElements.GradientEditor.MoveStop", "Move Gradient Stop", {.note = "Undo entry."});

} // namespace

Optional<GradientStopKind> GradientEditor::StripAt(Vec2 local) const noexcept {
    const Vec2 size = GetGeometry().size;
    const float strip = icons::GradientStopSize.y;
    if (local.x < 0 || local.x > size.x || local.y < 0 || local.y > size.y) {
        return {};
    }

    if (local.y < strip) {
        return GradientStopKind::Color;
    }

    return table_->HasAlpha() && local.y >= size.y - strip
               ? Optional<GradientStopKind>(GradientStopKind::Opacity)
               : Optional<GradientStopKind>{};
}

bool GradientEditor::IsStopAt(Vec2 position) const noexcept {
    const Optional<Vec2> local = LocalPoint(*this, position);
    return local && StopAt(*local) != nullptr;
}

const GradientStopMark* GradientEditor::StopAt(Vec2 local) const noexcept {
    const Optional<GradientStopKind> strip = StripAt(local);
    if (!strip) {
        return nullptr;
    }

    // 겹치면 가까운 것이고, 거리가 같으면 고른 것, 그다음은 위에 그린 것이다.
    const GradientStopMark* found = nullptr;
    float nearest = icons::GradientStopSize.x * 0.5f;
    for (const GradientStopMark& stop : table_->Stops(*strip)) {
        const float distance = math::Abs(TimeToX(stop.time) - local.x);
        if (!IsStopShown(stop)) {
            continue;
        }

        if (distance < nearest || (distance == nearest && !(found != nullptr && selected_ &&
                                                            found->SameKeys(*selected_)))) {
            nearest = distance;
            found = &stop;
        }
    }

    return found;
}

PointerReply GradientEditor::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, event.position);
    if (!initialized_ || !showStops_ || !local || !table_->HasSources()) {
        return Element::OnPointerEvent(event);
    }

    // 끌기를 시작한 포인터만 그 끌기를 잇고 끝낸다.
    if (gesture_ != Gesture::None && event.type != PointerEventType::Wheel &&
        !grip_.IsFrom(event)) {
        return {.handled = true};
    }

    switch (event.type) {
    case PointerEventType::Down:
        return OnPress(event, *local);
    case PointerEventType::Move:
        return OnMove(event, *local);
    case PointerEventType::Up:
        return OnRelease(event, *local);
    case PointerEventType::Cancel:
        CancelGesture();
        break;
    case PointerEventType::Wheel:
        break;
    }

    return Element::OnPointerEvent(event);
}

PointerReply GradientEditor::OnPress(const PointerEvent& event, Vec2 local) noexcept {
    // 이미 누르고 있으면 다른 단추는 무시한다.
    if (gesture_ != Gesture::None) {
        return {.handled = true};
    }

    if (event.button != input::MouseButton::Left && event.button != input::MouseButton::Right) {
        return Element::OnPointerEvent(event);
    }

    // 고른 것을 고치는 글자 칸이 선택이 바뀌기 전에 확정하게 초점을 먼저 받는다.
    TakePointerFocus(*this, event.userId);
    grip_ = PointerGrip::Of(event);
    // 열려 있던 메뉴와 색 고르기 창의 편집도 앞 정지점에서 끝낸다.
    menu_->Close();
    pickerAnchor_->Close();
    FinishLive(true);
    Sync();
    button_ = event.button;
    pressAt_ = local;
    const GradientStopMark* stop = StopAt(local);
    if (stop != nullptr) {
        const GradientStopMark pressed = *stop;
        grabOffset_ = pressed.time - XToTime(local.x);
        SelectMark(pressed);
        if (event.button == input::MouseButton::Left && event.clickCount == 2 &&
            table_->IsEditable(pressed.kind)) {
            menuOnStop_ = true;
            const bool color = pressed.kind == GradientStopKind::Color;
            if (auto opened = color ? OpenColorPicker(event.userId)
                                    : menu_->OpenAt(local, event.userId, FocusCause::Pointer);
                !opened) {
                Log::Warning(LogGradientInput, "The gradient stop editor could not open: {Error}",
                             ErrorCodeName(opened.Error()));
            }

            return {.handled = true};
        }
    }

    menuOnStop_ = stop != nullptr;
    gesture_ = event.button == input::MouseButton::Right ? Gesture::PressMenu
               : stop != nullptr                         ? Gesture::PressStop
                                                         : Gesture::PressEmpty;
    return {.handled = true, .capture = true};
}

void GradientEditor::MoveDraggedStop(Vec2 local) noexcept {
    double time = XToTime(local.x) + grabOffset_;
    if (clampToView_) {
        time = math::Clamp(time, time_.min, time_.max);
    }

    if (auto moved = WriteTime(time, EditChange::Interactive); !moved) {
        Log::Warning(LogGradientInput, "The dragged gradient stop could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
    }

    Sync();
}

PointerReply GradientEditor::OnMove(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None) {
        const Optional<GradientStopKind> strip = StripAt(local);
        if (!(strip == hoveredStrip_)) {
            hoveredStrip_ = strip;
            InvalidatePaint();
        }

        return Element::OnPointerEvent(event);
    }

    if (gesture_ == Gesture::PressStop && math::Abs(local.x - pressAt_.x) >= PointerDragThreshold &&
        table_->IsEditable(selected_ ? selected_->kind : GradientStopKind::Color)) {
        if (auto opened = OpenEdit(GradientMoveText); opened) {
            gesture_ = Gesture::MoveStop;
        } else {
            Log::Warning(LogGradientInput, "The gradient stop could not be dragged: {Error}",
                         ErrorCodeName(opened.Error()));
        }
    }

    if (gesture_ == Gesture::MoveStop) {
        MoveDraggedStop(local);
    }

    return {.handled = true};
}

PointerReply GradientEditor::OnRelease(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None || event.button != button_) {
        return Element::OnPointerEvent(event);
    }

    const Gesture ended = gesture_;
    if (ended == Gesture::MoveStop) {
        MoveDraggedStop(local);
    }

    gesture_ = Gesture::None;
    const Vec2 moved = local - pressAt_;
    const bool click =
        moved.x * moved.x + moved.y * moved.y < PointerDragThreshold * PointerDragThreshold;
    Result<void> done = Result<void>::Success();
    switch (ended) {
    case Gesture::MoveStop:
        done = CloseEdit(true);
        break;
    case Gesture::PressEmpty: {
        const Optional<GradientStopKind> strip = StripAt(pressAt_);
        if (!click) {
            break;
        }

        if (!strip || !table_->IsEditable(*strip)) {
            ClearSelection();
            break;
        }

        const Application* app = Application::Find(*this);
        Optional<LinearColor> color;
        if (app && app->IsControlDown(event.userId)) {
            color = LinearColor{1, 1, 1, 1};
        } else if (app && app->IsAltDown(event.userId)) {
            color = LinearColor{0, 0, 0, 0};
        }

        // 막대 옆 여백을 누르면 끝에 넣는다.
        done = AddStop(*strip, math::Clamp(XToTime(pressAt_.x), time_.min, time_.max), color);
        break;
    }
    case Gesture::PressMenu:
        if (click && (!menuOnStop_ || (selected_ && table_->IsEditable(selected_->kind)))) {
            done = menu_->OpenAt(local, event.userId, FocusCause::Pointer);
        }

        break;
    default:
        break;
    }

    if (!done) {
        Log::Warning(LogGradientInput, "The gradient could not be edited: {Error}",
                     ErrorCodeName(done.Error()));
    }

    return {.handled = true, .releaseCapture = true};
}

void GradientEditor::CancelGesture() noexcept {
    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    if (ended == Gesture::MoveStop) {
        (void)CloseEdit(false);
    }
}

void GradientEditor::OnPointerCaptureLost(PointerSource source, uint32 user,
                                          uint32 pointer) noexcept {
    if (grip_.Is(source, user, pointer)) {
        CancelGesture();
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

void GradientEditor::OnMouseLeave(uint32 user) noexcept {
    if (hoveredStrip_) {
        hoveredStrip_ = {};
        InvalidatePaint();
    }

    Element::OnMouseLeave(user);
}

bool GradientEditor::SupportsKeyboardFocus() const noexcept {
    return showStops_;
}

KeyReply GradientEditor::OnKeyEvent(const KeyEvent& key) noexcept {
    if (!initialized_ || !showStops_ || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    if (key.input.key == input::Key::Escape && (gesture_ != Gesture::None || selected_)) {
        if (gesture_ != Gesture::None) {
            CancelGesture();
        } else {
            ClearSelection();
        }

        return KeyReply::Handled();
    }

    // 끄는 동안 다른 명령은 받지 않는다(받은 것으로 해 밖의 단축키도 막는다).
    if (gesture_ != Gesture::None) {
        return KeyReply::Handled();
    }

    if (key.input.key == input::Key::Delete && selected_ && table_->IsEditable(selected_->kind)) {
        if (auto removed = RemoveSelected(); !removed) {
            Log::Warning(LogGradientInput, "The gradient stop could not be deleted: {Error}",
                         ErrorCodeName(removed.Error()));
        }

        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::ui
