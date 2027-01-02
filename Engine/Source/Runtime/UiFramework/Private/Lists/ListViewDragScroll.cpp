#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogListDrag{"UiFramework.ListView"};

} // namespace

void ListView::SetRightDragScrolling(bool enabled) noexcept {
    rightDragScrolling_ = enabled;
    if (!enabled) {
        StopGlide();
    }
}

bool ListView::IsRightDragScrolling() const noexcept {
    return grab_.IsScrolling();
}

PointerReply ListView::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    // 어느 누름이든 미끄러짐을 멈춘다(UE OnMouseButtonDown — 행 안의 단추가 처리한 누름도 멈춘다).
    StopGlide();
    // 오른쪽으로 끄는 동안 다른 단추는 먹는다.
    if (grab_.IsScrolling()) {
        return {.handled = true};
    }

    return Element::OnPreviewPointerDown(event);
}

void ListView::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    // 아직 끌기 시작하지 않은 누름은 목록을 벗어나면 처음부터 다시 잰다(UE OnMouseLeave).
    if (grabbing_ && !grab_.IsScrolling() && user == grabUser_) {
        ResetGrab();
    }
}

void ListView::ResetGrab() noexcept {
    (void)grab_.Cancel(PointerSource::Mouse, grabUser_, grabPointer_);
    grabbing_ = false;
    dragMoved_ = 0;
}

PointerReply ListView::DragScroll(const PointerEvent& event) noexcept {
    if (event.source != PointerSource::Mouse || (grabbing_ && !grab_.IsFrom(event))) {
        return {};
    }

    if (grab_.IsScrolling() && event.type == PointerEventType::Up &&
        event.button == input::MouseButton::Right) {
        // 여기서 먹으므로 바깥 패널은 이 놓음을 보지 못한다(문맥 메뉴가 열리지 않는다).
        const PointerReply reply = grab_.Release(GetGeometry());
        grabbing_ = false;
        InvalidatePaint();
        return reply;
    }

    if (event.type != PointerEventType::Move) {
        // 끄는 동안 다른 단추는 먹는다. 그 놓음이 capture를 풀지 않게 다시 잡는다. 취소는 capture를
        // 잃을 때 정리한다.
        const bool isButton =
            event.type == PointerEventType::Down || event.type == PointerEventType::Up;
        const bool held = grab_.IsScrolling() && isButton;
        return {.handled = held, .capture = held};
    }

    const Application* app = Application::Find(*this);
    const bool held =
        app != nullptr && app->IsPointerButtonDown(event.source, event.userId, event.pointerId,
                                                   input::MouseButton::Right);
    if (!held || !rightDragScrolling_ || !pointerScrolling_) {
        if (grabbing_ && !grab_.IsScrolling()) {
            ResetGrab();
        }

        return {};
    }

    // 누름을 행이 처리했어도 단추를 누른 채 움직이면 끈다(UE는 이동 때 단추만 본다). 끌기 전에는
    // capture를 잡지 않아 짧은 누름의 놓음이 행과 패널에 그대로 간다.
    if (!grabbing_) {
        AffineTransform2D inverse;
        if (!GetGeometry().render.TryInverse(inverse)) {
            return {};
        }

        (void)grab_.Press(event, inverse.Apply(event.position));
        grabbing_ = true;
        grabUser_ = event.userId;
        grabPointer_ = event.pointerId;
        dragMoved_ = 0;
        return {};
    }

    const Optional<float> dragged = grab_.Drag(event, GetGeometry(), maxOffset_ > 0);
    if (!grab_.IsScrolling()) {
        return {};
    }

    if (dragged) {
        const double before = offset_;
        (void)MoveScrollOffset(math::Clamp(before - *dragged, 0.0, maxOffset_));
        const float moved = static_cast<float>(offset_ - before);
        grab_.Follow(-moved);
        dragMoved_ += moved;
        InvalidatePaint();
    }

    StartGlideTimer();
    PointerReply reply = grab_.HeldReply();
    reply.capture = true;
    return reply;
}

void ListView::StartGlideTimer() noexcept {
    if (glideTimer_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                       [this](double seconds) noexcept { AdvanceGlide(seconds); }));
    if (!timer) {
        // 끌기는 그대로 되고 놓은 뒤 미끄러지지 않는다.
        Log::Warning(LogListDrag, "The list could not start its scroll timer: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    glideTimer_ = Move(timer.Value());
}

void ListView::AdvanceGlide(double seconds) noexcept {
    // 이동 사건이 아니라 프레임마다 잰다. 손을 멈춘 채 놓으면 미끄러지지 않는다.
    if (grab_.IsScrolling()) {
        glide_.AddSample(dragMoved_, seconds);
        dragMoved_ = 0;
        return;
    }

    const float step = glide_.Advance(seconds);
    const double before = offset_;
    if (step != 0) {
        (void)MoveScrollOffset(math::Clamp(before + step, 0.0, maxOffset_));
    }

    // 끝에 닿았거나 다 멈췄다.
    if (!glide_.IsMoving() || offset_ == before) {
        StopGlide();
    }
}

void ListView::StopGlide() noexcept {
    glide_.Stop();
    if (!grab_.IsScrolling()) {
        glideTimer_.Reset();
    }
}

Result<void> ListView::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    if (auto painted = Element::OnPaintOverlay(list, layer); !painted) {
        return painted;
    }

    return grab_.PaintCursor(list, GetGeometry(), layer);
}

} // namespace rocks::ui
