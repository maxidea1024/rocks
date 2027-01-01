#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 대화 목록이 창에 시키는 일이다. AssistantActions처럼 화면은 다음 프레임에 맞춘다.
//
// id는 AgentChatRecord::id다. 이미 지운 대화면 아무 일도 없다.
class AssistantChatActions {
public:
    virtual void ShowChats(bool shows) noexcept = 0;
    // 지금 대화가 비었으면 입력 칸에 초점만 준다.
    virtual void NewChat() noexcept = 0;
    virtual void OpenChat(StringView id) noexcept = 0;
    virtual void RenameChat(StringView id, StringView title) noexcept = 0;
    virtual void PinChat(StringView id, bool pinned) noexcept = 0;
    virtual void CopyChat(StringView id) noexcept = 0;
    // 대화를 열고 그 안에서 찾는 칸을 연다.
    virtual void FindInChat(StringView id) noexcept = 0;
    // 되돌릴 수 없으므로 먼저 묻는다.
    virtual void DeleteChat(StringView id) noexcept = 0;
    // index는 AgentChatSelection::Agents의 자리다.
    virtual void ChooseAgent(usize index) noexcept = 0;
    // 그 에이전트가 쓸 프로그램의 경로다. 이 PC에 없으면 거짓이다.
    virtual bool FindProgram(usize index, String& program) const noexcept = 0;
    virtual void OpenAgentSettings() noexcept = 0;
    virtual void RefreshChats() noexcept = 0;

protected:
    ~AssistantChatActions() = default;
};

} // namespace rocks::editor
