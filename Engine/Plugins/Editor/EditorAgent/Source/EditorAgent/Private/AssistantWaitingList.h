#pragma once

#include "AgentChat.h"
#include "AssistantComposerActions.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class ScrollView;

} // namespace rocks::ui

namespace rocks::editor {

// 앞 차례가 끝나기를 기다리는 말들이다. 입력 칸 위에 한 줄씩 보이고, 고치거나 지울 수 있다. 차례가
// 멈춰서 남은 것이면 보내는 단추가 있다.
class AssistantWaitingList final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantWaitingList, Frame)

public:
    AssistantWaitingList(Allocator& allocator, AssistantParts& parts,
                         AssistantComposerActions& actions) noexcept;
    ~AssistantWaitingList() noexcept override;

    Result<void> Build() noexcept;
    // held는 멈춘 뒤라 사용자가 보낼 때까지 기다리는지다. chat이 nullptr이면 비운다.
    Result<void> Refresh(const AgentChat* chat, bool held) noexcept;

private:
    SharedPtr<ui::Element> MakeRow(const AgentChatWaiting& waiting) noexcept;

    AssistantParts& parts_;
    AssistantComposerActions& actions_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::VerticalStack> list_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::Element> send_;
    Array<uint64> shown_;
    bool held_ = false;
    bool behindOthers_ = false;
    bool drawn_ = false;
};

} // namespace rocks::editor
