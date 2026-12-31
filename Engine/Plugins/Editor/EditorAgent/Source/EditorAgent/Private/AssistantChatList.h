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

    bool SupportsKeyboardFocus() const noexcept override {
        return false;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::NavigationBoundary OnNavigation(uint32 user,
                                        ui::FocusDirection direction) noexcept override;
};

} // namespace rocks::editor
