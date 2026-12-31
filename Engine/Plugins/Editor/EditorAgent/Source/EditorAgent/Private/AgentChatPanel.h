#pragma once

#include "AgentChat.h"
#include "AgentChatSelection.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/KeyReply.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class EditableTextBox;
struct KeyEvent;
class MarkdownView;
class ScrollView;
class TextComboBox;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

inline constexpr StringView AgentChatPanelId = "AgentChat";
inline constexpr TextLiteral AgentChatPanelName = Loc("EditorAgent.Chat.Panel", "AI Agent");

// 에이전트와 대화하는 패널이다. 위에 에이전트를 고르는 목록과 새 대화 단추, 가운데에 주고받은
// 말, 아래에 상태와 입력 칸이 있다. 에이전트가 허락을 물으면 입력 칸 위에 고를 단추가 나온다.
// Enter는 보내고 Shift+Enter는 줄을 바꾼다. 맨 아래를 보고 있으면 새 글을 따라 내려간다.
//
// 단추를 누른 자리에서는 화면을 고치지 않는다(누른 단추가 없어질 수 있다). 대화와 목록의 Revision이
// 바뀌면 NeedsRefresh가 참이 되고, 주인이 다음 프레임에 Refresh를 부른다.
//
// 수명: chat과 agents는 이 요소보다 오래 산다. 소유 스레드 전용이다.
class AgentChatPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AgentChatPanel, ui::Element)

public:
    AgentChatPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                   AgentChat& chat, AgentChatSelection& agents) noexcept;
    ~AgentChatPanel() noexcept override;

    // 한 번만 부른다(AlreadyExists). 오류: shaper 없음 InvalidArgument, 부품 만들기 오류.
    Result<void> Initialize() noexcept;
    // 화면이 대화나 에이전트 목록보다 오래됐는지다.
    bool NeedsRefresh() const noexcept;
    // 대화나 에이전트 목록이 바뀌었으면 화면을 맞춘다.
    void Refresh() noexcept;
    // 입력 칸의 글을 보낸다. 보내지 못하면 글을 남긴다.
    void Submit() noexcept;

    // 시험 접근이다.
    ui::EditableTextBox* Input() const noexcept {
        return input_.Get();
    }

    ui::ActionButton* SendButton() const noexcept {
        return send_.Get();
    }

    ui::TextComboBox* AgentBox() const noexcept {
        return agentBox_.Get();
    }

    // 허락을 묻는 동안의 단추들이다. 없으면 비어 있다.
    Span<const SharedPtr<ui::ActionButton>> RequestButtons() const noexcept {
        return requestButtons_.View();
    }

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    StringView StatusText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 대화의 한 덩어리를 보이는 줄이다. 답이면 markdown이 있다.
    struct Row {
        uint64 number = 0;
        uint32 revision = 0;
        SharedPtr<ui::Element> element{};
        SharedPtr<ui::MarkdownView> markdown{};
    };

    Result<SharedPtr<ui::Element>> MakeBar() noexcept;
    Result<SharedPtr<ui::Element>> MakeInput() noexcept;
    Result<SharedPtr<ui::Element>> MakeRequest() noexcept;
    Result<SharedPtr<ui::TextLabel>> MakeWrappedLabel(const Text& text, float fontSize) noexcept;
    Result<void> AddRow(const AgentChatEntry& entry) noexcept;
    Result<void> ShowRows() noexcept;
    Result<void> ShowRequest() noexcept;
    Result<void> ShowAgents() noexcept;
    Text TextOf(const AgentChatEntry& entry) const noexcept;
    Text StatusOf() const noexcept;
    void PressSend() noexcept;
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;
    void OnScrolled(float offset) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    AgentChat& chat_;
    AgentChatSelection& agents_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextLabel> status_;
    SharedPtr<ui::TextLabel> hint_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::VerticalStack> list_;
    SharedPtr<ui::TextComboBox> agentBox_;
    SharedPtr<ui::Element> request_; // 허락을 묻는 자리다. 묻지 않으면 접는다
    SharedPtr<ui::TextLabel> requestTitle_;
    SharedPtr<ui::VerticalStack> requestOptions_;
    Array<SharedPtr<ui::ActionButton>> requestButtons_;
    SharedPtr<ui::EditableTextBox> input_;
    SharedPtr<ui::ActionButton> send_;
    Array<Row> rows_;
    uint64 shownRevision_ = 0;
    uint64 shownAgents_ = 0;
    uint64 shownRequest_ = 0; // 보이는 허락의 번호(0이면 없음)
    // 새 글을 따라 내려가는지다.
    bool follow_ = true;
};

} // namespace rocks::editor
