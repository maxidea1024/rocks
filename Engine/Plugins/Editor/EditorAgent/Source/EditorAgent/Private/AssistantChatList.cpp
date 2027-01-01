#include "AssistantChatList.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::editor {

namespace {

// 아직 재지 않은 행에 쓰는 높이다. 두세 줄의 답이나 접힌 카드만큼이다.
constexpr float EstimatedRow = 96.0f;
// 화면을 넘길 때 남기는 읽던 줄이다.
constexpr float PageOverlap = 48.0f;

} // namespace

Result<void> AssistantChatList::Build() noexcept {
    SetSelectionMode(ui::ListSelectionMode::None);
    SetRowPainting(ui::ListRowPainting::None);
    SetRowHeightMode(ui::ListRowHeightMode::Measured);
    // 막대가 나와도 글의 폭이 그대로다. 막대는 글의 옆 여백 위에 놓인다.
    SetScrollBarPlacement(ui::ScrollBarPlacement::Overlay);
    SetFollowsEnd(true);
    if (auto least = SetRowHeight(1.0f); !least) {
        return least;
    }

    if (auto estimated = SetEstimatedRowHeight(EstimatedRow); !estimated) {
        return estimated;
    }

    return SetWheelStep(ui::WheelScrollStep);
}

void AssistantChatList::ScrollPage(bool down, float covered) noexcept {
    const double step = math::Max(PageOverlap, GetGeometry().size.y - covered - PageOverlap);
    const double next = math::Clamp(ScrollOffset() + (down ? step : -step), 0.0, MaxScrollOffset());
    // 유한한 값이라 실패하지 않는다.
    static_cast<void>(SetScrollOffset(next));
}

void AssistantChatList::TakeFocus(uint32 user, const SharedPtr<ui::Element>& left) noexcept {
    ui::Application* const application = ui::Application::Find(*this);
    if (application == nullptr) {
        return;
    }

    holdsFocus_ = true;
    holdsFocus_ = static_cast<bool>(application->SetFocus(user, *this));
    focusUser_ = user;
    left_ = holdsFocus_ ? left : SharedPtr<ui::Element>();
}

void AssistantChatList::ReturnFocus() noexcept {
    ui::Application* const application = left_ ? ui::Application::Find(*left_) : nullptr;
    if (application != nullptr) {
        // 초점이 옮겨 가면 left_를 놓으므로 먼저 옮겨 쥔다.
        const SharedPtr<ui::Element> left = Move(left_);
        static_cast<void>(application->SetFocus(focusUser_, left));
    }
}

void AssistantChatList::OnFocusLost(uint32 user) noexcept {
    holdsFocus_ = false;
    left_ = {};
    ListView::OnFocusLost(user);
}

ui::PointerReply AssistantChatList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 목록은 행 누름을 처리했다고 답한다. 그러면 창이 초점을 받지 못한다.
    return event.source == ui::PointerSource::Mouse && event.type == ui::PointerEventType::Down
               ? ui::PointerReply{}
               : ListView::OnPointerEvent(event);
}

ui::KeyReply AssistantChatList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 글이 보이지 않아도 고른 것은 그대로다. 복사만 넘긴다.
    ui::RichText* const text = ui::ElementCast<ui::RichText>(left_.Get());
    return text != nullptr && key.chord.key == input::Key::C ? text->OnKeyEvent(key)
                                                             : Element::OnKeyEvent(key);
}

ui::NavigationBoundary AssistantChatList::OnNavigation(uint32 user,
                                                       ui::FocusDirection direction) noexcept {
    return Element::OnNavigation(user, direction);
}

} // namespace rocks::editor
