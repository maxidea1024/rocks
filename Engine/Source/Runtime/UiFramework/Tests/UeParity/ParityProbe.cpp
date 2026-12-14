#include "ParityProbe.h"

namespace rocks::ui::ue_parity {

namespace parity_probe_file {

// 규칙 값 셋(ParityNavRule·NavigationRule·ParityResult의 Escape 뒤)은 같은 순서다 — 장면은
// ParityNavRule을 NavigationRule로, 기록은 NavigationRule을 ParityResult로 그대로 바꾼다.
template <typename Rule>
constexpr bool SameRuleOrder(Rule escape, Rule stop, Rule wrap, Rule explicitRule, Rule custom,
                             Rule customBoundary) noexcept {
    return static_cast<uint8>(stop) == static_cast<uint8>(escape) + 1 &&
           static_cast<uint8>(wrap) == static_cast<uint8>(escape) + 2 &&
           static_cast<uint8>(explicitRule) == static_cast<uint8>(escape) + 3 &&
           static_cast<uint8>(custom) == static_cast<uint8>(escape) + 4 &&
           static_cast<uint8>(customBoundary) == static_cast<uint8>(escape) + 5;
}

static_assert(static_cast<uint8>(ParityNavRule::Escape) ==
              static_cast<uint8>(NavigationRule::Escape));
static_assert(SameRuleOrder(ParityNavRule::Escape, ParityNavRule::Stop, ParityNavRule::Wrap,
                            ParityNavRule::Explicit, ParityNavRule::Custom,
                            ParityNavRule::CustomBoundary));
static_assert(SameRuleOrder(NavigationRule::Escape, NavigationRule::Stop, NavigationRule::Wrap,
                            NavigationRule::Explicit, NavigationRule::Custom,
                            NavigationRule::CustomBoundary));
static_assert(SameRuleOrder(ParityResult::Escape, ParityResult::Stop, ParityResult::Wrap,
                            ParityResult::Explicit, ParityResult::Custom,
                            ParityResult::CustomBoundary));
// 장면의 방향 배열은 FocusDirection 순서다(Left, Right, Up, Down, Next, Previous).
static_assert(ParityNavDirections == NavigationDirectionCount &&
              static_cast<usize>(FocusDirection::Next) == 4);

} // namespace parity_probe_file

ParityRecorder::ParityRecorder(Allocator& allocator) noexcept : lines_(allocator) {
}

void ParityRecorder::Begin() noexcept {
    lines_.Clear();
    step_ = NoIndex;
    active_ = true;
    overflowed_ = false;
}

void ParityRecorder::End() noexcept {
    active_ = false;
}

void ParityRecorder::SetStep(uint16 step) noexcept {
    step_ = step;
}

void ParityRecorder::Add(uint16 node, ParityEvent event, ParityPhase phase,
                         ParityResult result) noexcept {
    if (!active_) {
        return;
    }

    if (!lines_.TryPushBack({step_, node, event, phase, result})) {
        overflowed_ = true;
    }
}

ParityProbe::ParityProbe(Allocator& allocator, const NodeDesc& desc, uint16 index,
                         ParityRecorder& recorder) noexcept
    : Element(allocator), desc_(desc), index_(index), recorder_(recorder) {
}

Vec2 ParityProbe::ComputeDesiredSize(float) const noexcept {
    Vec2 desired{desc_.probe.size.x, desc_.probe.size.y};
    // UE SCompoundWidget처럼 접힌 자식은 크기가 없다.
    if (ChildCount() != 0 && ChildAt(0)->GetVisibility() != Visibility::Collapsed) {
        const Vec2 child = ChildAt(0)->GetDesiredSize();
        desired = {desired.x > child.x ? desired.x : child.x,
                   desired.y > child.y ? desired.y : child.y};
    }

    return desired;
}

Result<void> ParityProbe::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (ChildCount() != 0) {
        return ChildAt(0)->ArrangeIfNeeded(geometry);
    }

    return Result<void>::Success();
}

bool ParityProbe::SupportsKeyboardFocus() const noexcept {
    return desc_.probe.focusable;
}

PointerReply ParityProbe::Respond(ParityEvent event, uint32 handled, ParityPhase phase) noexcept {
    const bool isHandled = (handled & EventBit(event)) != 0;
    recorder_.Add(index_, event, phase,
                  isHandled ? ParityResult::Handled : ParityResult::Unhandled);
    PointerReply reply;
    reply.handled = isHandled;
    reply.capture =
        isHandled && phase == ParityPhase::Bubble && (desc_.probe.captures & EventBit(event)) != 0;
    reply.releaseCapture =
        isHandled && phase == ParityPhase::Bubble && (desc_.probe.releases & EventBit(event)) != 0;
    return reply;
}

PointerReply ParityProbe::OnPreviewPointerDown(const PointerEvent&) noexcept {
    return Respond(ParityEvent::PointerDown, desc_.probe.previewHandles, ParityPhase::Preview);
}

PointerReply ParityProbe::OnPointerEvent(const PointerEvent& event) noexcept {
    switch (event.type) {
    case PointerEventType::Down:
        return Respond(ParityEvent::PointerDown, desc_.probe.handles, ParityPhase::Bubble);
    case PointerEventType::Up:
        return Respond(ParityEvent::PointerUp, desc_.probe.handles, ParityPhase::Bubble);
    case PointerEventType::Move:
        return Respond(ParityEvent::PointerMove, desc_.probe.handles, ParityPhase::Bubble);
    case PointerEventType::Wheel:
    case PointerEventType::Cancel:
        break;
    }

    return {};
}

void ParityProbe::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    recorder_.Add(index_, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None);
}

void ParityProbe::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    recorder_.Add(index_, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None);
}

void ParityProbe::OnFocusReceived(uint32 user) noexcept {
    Element::OnFocusReceived(user);
    recorder_.Add(index_, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None);
}

void ParityProbe::OnFocusLost(uint32 user) noexcept {
    Element::OnFocusLost(user);
    recorder_.Add(index_, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None);
}

bool ParityProbe::OnPreviewKeyDown(uint32, const input::InputEvent&) noexcept {
    return Respond(ParityEvent::KeyDown, desc_.probe.previewHandles, ParityPhase::Preview).handled;
}

KeyReply ParityProbe::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyUp) {
        return KeyReply::FromHandled(
            Respond(ParityEvent::KeyUp, desc_.probe.handles, ParityPhase::Bubble).handled);
    }

    if ((desc_.probe.handles & EventBit(ParityEvent::KeyDown)) != 0) {
        return KeyReply::FromHandled(
            Respond(ParityEvent::KeyDown, desc_.probe.handles, ParityPhase::Bubble).handled);
    }

    // 처리하지 않는 키는 Element 기본 동작을 따른다. 초점 받을 수 있는 요소는 navigation 키를
    // navigation 응답으로 바꾼다(UE 덤프 SParityProbe와 같다 — 47.3절). keyNavigation이 거짓이면
    // 기본 동작을 부르지 않는다(키를 바꾸지 않는 초점 요소 — 47.3.5절).
    const KeyReply reply =
        desc_.probe.keyNavigation ? Element::OnKeyEvent(key) : KeyReply::Unhandled();
    recorder_.Add(index_, ParityEvent::KeyDown, ParityPhase::Bubble,
                  reply.IsHandled() ? ParityResult::Handled : ParityResult::Unhandled);
    return reply;
}

NavigationBoundary ParityProbe::OnNavigation(uint32 user, FocusDirection direction) noexcept {
    // 규칙은 장면이 SetNavigationRule로 정했다. 돌려준 규칙 이름을 결과로 적는다(47.3.5절).
    const NavigationBoundary boundary = Element::OnNavigation(user, direction);
    constexpr auto firstRule = static_cast<uint8>(ParityResult::Escape);
    recorder_.Add(index_, ParityEvent::Navigation, ParityPhase::Bubble,
                  static_cast<ParityResult>(firstRule + static_cast<uint8>(boundary.rule)));
    return boundary;
}

} // namespace rocks::ui::ue_parity
