#pragma once

#include "AgentChatSession.h"
#include "AssistantChatActions.h"
#include "AssistantParts.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class InlineEditableText;

} // namespace rocks::ui

namespace rocks::editor {

// 목록의 대화 하나다. 누르면 열고, ⋮나 오른쪽 클릭으로 이름을 고치고 고정하고 복사하고 지운다.
class AssistantChatRow final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantChatRow, Frame)

public:
    // parts와 actions는 이 객체보다 오래 산다.
    AssistantChatRow(Allocator& allocator, AssistantParts& parts,
                     AssistantChatActions& actions) noexcept;
    ~AssistantChatRow() noexcept override;

    Result<void> Build(StringView id) noexcept;

    struct Shown {
        bool selected = false;
        // 접힌 옆줄이다. 제목의 앞 글자만 보인다.
        bool narrow = false;
        // 다른 에이전트의 대화라 이름을 붙인다(찾기에서만 보인다).
        bool tellsAgent = false;
    };

    // 바뀐 것만 고친다. 프레임마다 불러도 된다.
    Result<void> Refresh(const AgentChatSession& chat, const Shown& shown) noexcept;

    StringView Id() const noexcept {
        return id_.View();
    }

    bool IsRenaming() const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    // 하나만 보인다. 사용자가 할 일이 있는 것이 먼저다.
    enum class Mark : uint8 {
        None,
        Asks,
        Works,
        Unseen
    };

    static Mark MarkOf(const AgentChatSession& chat) noexcept;
    void ShowMark(Mark mark) noexcept;
    void ShowMore() noexcept;
    // 여백과 간격을 놓는다. 이름을 바꾸는 동안에는 칸이 왼쪽으로 넓어진다.
    void ArrangeRow() noexcept;
    Result<void> FillMenu(ui::MenuBuilder& menu) noexcept;
    void StartRenaming() noexcept;

    AssistantParts& parts_;
    AssistantChatActions& actions_;
    String id_;
    String title_;
    SharedPtr<ui::Button> button_;
    SharedPtr<ui::HorizontalStack> row_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Element> spinner_;
    SharedPtr<ui::InlineEditableText> name_;
    // 접힌 줄의 이름이다. 앞 글자만 보이고 끝이 흐려진다.
    SharedPtr<ui::TextLabel> narrowName_;
    SharedPtr<ui::TextLabel> agent_;
    SharedPtr<AssistantMenu> more_;
    SharedPtr<AssistantMenu> context_;
    Shown shown_{};
    Mark mark_ = Mark::None;
    uint32 hovers_ = 0;
    bool drawn_ = false;
    bool pinned_ = false;
    bool renames_ = false;
};

} // namespace rocks::editor
