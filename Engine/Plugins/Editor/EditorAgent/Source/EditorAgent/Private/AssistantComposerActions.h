#pragma once

#include "AssistantMention.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

// 입력 칸이 창에 시키는 일이다. AssistantActions처럼 화면은 다음 프레임에 맞춘다.
class AssistantComposerActions {
public:
    // 쓴 글과 붙인 것을 보낸다. 보냈으면 다음 Refresh가 칸을 비운다.
    virtual void Submit() noexcept = 0;
    virtual void StopWork() noexcept = 0;
    // 쓰다 만 글을 대화에 적어 둔다.
    virtual void DraftChanged(StringView text) noexcept = 0;

    // option과 value는 AgentChatOption의 것이다.
    virtual void ChooseOption(StringView option, StringView value) noexcept = 0;

    virtual Result<void> FillAttachMenu(ui::MenuBuilder& menu) noexcept = 0;
    // index는 보인 순서다.
    virtual void RemoveAttachment(usize index) noexcept = 0;
    // 클립보드에 글이 없을 때 그림을 붙인다.
    virtual bool CanPastePicture() const noexcept = 0;
    virtual void PastePicture() noexcept = 0;

    // 기다리는 말을 입력 칸으로 되돌린다.
    virtual void EditWaiting(uint64 number) noexcept = 0;
    virtual void RemoveWaiting(uint64 number) noexcept = 0;
    // 멈춘 뒤 남은 말을 보낸다.
    virtual void SendWaiting() noexcept = 0;

    // text로 시작하거나 text가 든 Actor와 에셋을 out에 채운다.
    virtual void SearchMentions(StringView text, Array<AssistantMention>& out) noexcept = 0;
    virtual void AddMention(const AssistantMention& mention) noexcept = 0;

    // 앞서 보낸 말이다. 0이 마지막에 보낸 것이다. 없으면 빈 글이다.
    virtual StringView SentMessage(usize back) const noexcept = 0;
    // 허락을 기다리는 카드에 초점을 준다. 없으면 거짓이다.
    virtual bool FocusRequest(uint32 user) noexcept = 0;

protected:
    ~AssistantComposerActions() = default;
};

} // namespace rocks::editor
