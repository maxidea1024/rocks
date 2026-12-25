#include <UiFramework/Scrolling/GrabScroll.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::ui {

namespace {

bool ToLocalPoint(const Geometry& geometry, Vec2 window, Vec2& local) noexcept {
    AffineTransform2D inverse;
    if (!geometry.render.TryInverse(inverse)) {
        return false;
    }

    local = inverse.Apply(window);
    return local.IsFinite();
}

} // namespace

bool GrabScroll::IsPressed() const noexcept {
    return pressed_;
}

bool GrabScroll::IsScrolling() const noexcept {
    return scrolling_;
}

bool GrabScroll::IsFrom(const PointerEvent& event) const noexcept {
    return pressed_ && event.pointerId == pointer_ && event.userId == user_;
}

PointerReply GrabScroll::Press(const PointerEvent& event, Vec2 local) noexcept {
    pressed_ = true;
    scrolling_ = false;
    travel_ = 0;
    lastY_ = local.y;
    pointer_ = event.pointerId;
    user_ = event.userId;
    return {.handled = true, .capture = true};
}

Optional<float> GrabScroll::Drag(const PointerEvent& event, const Geometry& geometry,
                                 bool canScroll) noexcept {
    Vec2 local{};
    if (!ToLocalPoint(geometry, event.position, local)) {
        return {};
    }

    // 커서를 잠갔으면 Application이 준 이동량(창 좌표)을 로컬로 바꾼다. 위치는 잠금 자리에
    // 머문다(23.5절).
    float delta = 0;
    Vec2 moved{};
    if (event.hasDelta && ToLocalPoint(geometry, event.position + event.delta, moved)) {
        delta = moved.y - local.y;
    } else {
        delta = local.y - lastY_;
        lastY_ = local.y;
    }

    // 넘칠 때만 끌기 스크롤이다(UE IsRightClickScrolling — 막대가 필요할 때). 끈 양이 문턱을
    // 넘으면 내용을 잡아 끄는 방향으로 옮긴다(UE OnMouseMove 823–857행).
    if (!canScroll) {
        return {};
    }

    travel_ += math::Abs(delta);
    if (travel_ < PointerDragThreshold) {
        return {};
    }

    // 스크롤이 시작된 자리가 잡은 손의 자리다. 커서는 그동안 숨긴다(UE
    // UseHighPrecisionMouseMovement).
    if (!scrolling_) {
        scrolling_ = true;
        cursor_ = local;
    }

    return delta;
}

void GrabScroll::Follow(float moved) noexcept {
    cursor_.y += moved;
}

PointerReply GrabScroll::HeldReply() const noexcept {
    return {.handled = true, .lockCursor = scrolling_};
}

PointerReply GrabScroll::Release(const Geometry& geometry) noexcept {
    const bool scrolled = scrolling_;
    pressed_ = false;
    scrolling_ = false;
    travel_ = 0;
    PointerReply reply{.handled = true, .releaseCapture = true};
    // 끌어 스크롤했으면 커서를 잡은 글자로 되돌린다(UE OnMouseButtonUp SetMousePos).
    if (scrolled) {
        reply.releaseCursorAt = geometry.render.Apply(cursor_);
    }

    return reply;
}

bool GrabScroll::Cancel(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (!pressed_ || source != PointerSource::Mouse || user != user_ || pointer != pointer_) {
        return false;
    }

    const bool scrolled = scrolling_;
    pressed_ = false;
    scrolling_ = false;
    travel_ = 0;
    return scrolled;
}

Result<void> GrabScroll::PaintCursor(PaintList& list, const Geometry& geometry,
                                     int32 layer) const noexcept {
    if (!scrolling_) {
        return Result<void>::Success();
    }

    // 진짜 커서는 숨어 있다(UE SMultiLineEditableText OnPaint "SoftwareCursor_Grab" — 23.5절).
    const Vec2 size = icons::Icon16;
    const auto cursor = geometry.MakeChild(
        size, {1, 0, 0, 1, cursor_.x - size.x * 0.5f, cursor_.y - size.y * 0.5f}, {}, {});
    const StyleBrush grab = StyleBrush::SvgForeground(icons::CursorGrab, size);
    return list.TryAddBrush(cursor, grab.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
