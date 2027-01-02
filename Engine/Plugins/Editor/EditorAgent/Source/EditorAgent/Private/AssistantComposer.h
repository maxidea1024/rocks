#pragma once

#include "AgentChat.h"
#include "AssistantComposerActions.h"
#include "AssistantMention.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

class AssistantChips;
class AssistantComposerBar;
class AssistantInput;
class AssistantMentionList;

// 입력 칸이다: 붙인 것, 글, 아래 줄(붙이기·모드·모델·노력·보내기).
//
// 글과 붙인 것은 AgentChat::Draft에 산다. 이 요소는 그것을 보이고 고친 글을 알린다.
class AssistantComposer final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantComposer, Frame)

public:
    AssistantComposer(Allocator& allocator, AssistantParts& parts,
                      AssistantComposerActions& actions) noexcept;
    ~AssistantComposer() noexcept override;

    Result<void> Build() noexcept;

    struct Shown {
        // nullptr이면 대화가 없다.
        AgentChat* chat = nullptr;
        // 보낼 때 저절로 붙는 것이다(지금 고른 Actor). 사용자가 붙인 것 앞에 보인다.
        Span<const AgentChatAttachment> selection{};
        AgentChatSendKey sendKey = AgentChatSendKey::Enter;
        // 말할 수 있는 대화인지다.
        bool open = false;
        // 한 말이 없는 대화다.
        bool fresh = false;
    };

    Result<void> Refresh(const Shown& shown) noexcept;
    // 다음 Refresh가 대화의 Draft를 다시 읽는다. 대화를 바꾸거나 글을 밖에서 고친 뒤에 부른다.
    void ReadDraft() noexcept {
        readsDraft_ = true;
    }

    // 대화가 사라지기 전에 부른다. 다음 Refresh까지 대화를 읽지 않는다.
    void ForgetChat() noexcept;
    void Focus() noexcept;

    // @ 목록이다. 창이 입력 칸 위에 겹쳐 놓는다.
    const SharedPtr<AssistantMentionList>& Mentions() const noexcept {
        return mentionList_;
    }

    AssistantInput& Input() const noexcept {
        return *input_;
    }

    // 높이가 panelHeight인 창에서 이 폭으로 놓을 높이다. 창이 낮으면 글이 덜 커지고 안에서
    // 스크롤한다(AssistantLayout::InputLines). 창이 배치하는 중에 부르므로, 줄 수가 그대로면 배치를
    // 다시 요청하지 않는다.
    float FitHeight(float width, float panelHeight, bool hasFloats) noexcept;

    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;
    ui::KeyReply PreviewMentionKey(const ui::KeyChord& chord) noexcept;
    void OnTextChanged(StringView text) noexcept;
    void FindMentions() noexcept;
    void PickMention(usize index) noexcept;
    // 앞서 보낸 말을 부른다. 부를 것이 없으면 거짓이다.
    bool Recall(bool older) noexcept;
    void ShowOutline() noexcept;

    AssistantParts& parts_;
    AssistantComposerActions& actions_;
    SharedPtr<AssistantChips> chips_;
    SharedPtr<AssistantInput> input_;
    SharedPtr<AssistantComposerBar> bar_;
    SharedPtr<AssistantMentionList> mentionList_;
    Array<AssistantMention> mentions_;
    Shown shown_{};
    // 부른 앞 말의 순서에 1을 더한 것이다. 0이면 쓰던 글이다.
    usize recalled_ = 0;
    bool readsDraft_ = true;
    bool hinted_ = false;
    bool fresh_ = false;
    bool focused_ = false;
};

} // namespace rocks::editor
