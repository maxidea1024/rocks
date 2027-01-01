#pragma once

#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

// 대화를 보이는 가상 목록이다. 보이는 행만 만든다. 행은 고르는 항목이 아니라 읽는 글이므로 마우스
// 누름과 방향키를 행 안의 것과 바깥에 넘기고, 초점을 받지 않는다. 맨 아래를 따라간다.
class AssistantChatList final : public ui::ListView {
    ROCKS_UI_ELEMENT(AssistantChatList, ListView)

public:
    AssistantChatList(Allocator& allocator, ui::TableRowSource& source) noexcept
        : ListView(allocator, source) {
    }

    // 한 번만 부른다. 실패는 할당 오류다.
    Result<void> Build() noexcept;
    // 한 화면을 넘긴다. 읽던 줄이 조금 남는다. covered는 떠 있는 것에 가려진 높이다.
    void ScrollPage(bool down, float covered) noexcept;

    // 초점을 가진 left가 화면 밖으로 나갔을 때 대신 받는다. 그래야 Esc, PageUp, End가 그대로 듣고,
    // left에서 고른 글을 Ctrl+C로 복사할 수 있다.
    void TakeFocus(uint32 user, const SharedPtr<ui::Element>& left) noexcept;
    // 나갔던 글이 화면에 돌아왔으면 초점을 돌려준다. 고른 곳이 다시 진하게 보인다.
    void ReturnFocus() noexcept;

    // 평소에는 받지 않는다. 대화의 빈 곳을 누르면 창이 입력 칸에 초점을 준다.
    bool SupportsKeyboardFocus() const noexcept override {
        return holdsFocus_;
    }

    bool IsTabStop() const noexcept override {
        return false;
    }

    void OnFocusLost(uint32 user) noexcept override;

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::NavigationBoundary OnNavigation(uint32 user,
                                        ui::FocusDirection direction) noexcept override;

private:
    bool holdsFocus_ = false;
    uint32 focusUser_ = 0;
    // 초점을 넘긴 요소다. 화면 밖이라도 고른 글을 잃지 않게 쥔다.
    SharedPtr<ui::Element> left_;
};

} // namespace rocks::editor
