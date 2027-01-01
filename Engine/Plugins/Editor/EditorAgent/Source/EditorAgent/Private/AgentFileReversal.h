#pragma once

#include "AgentChatFileChange.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 에이전트가 고친 파일을 앞 내용으로
// 되돌린다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.7절). 디스크의 내용이 에이전트가 쓴
// 것이나 그 앞의 것일 때만 쓴다. 줄바꿈의 모양과 BOM은 보지 않고 견주고, 쓸 때는 지금 파일의 것을
// 따른다.
namespace rocks::editor {

enum class AgentFileState : uint8 {
    Applied,   // 에이전트가 쓴 그대로다. 되돌릴 수 있다
    Reverted,  // 앞 내용이다. 다시 적용할 수 있다
    Changed,   // 뒤에 바뀌었다
    NotKept,   // 앞 내용을 갖고 있지 않다
    Outside,   // 프로젝트 밖의 파일이다
    Unreadable // 읽지 못했다
};

// project는 프로젝트 폴더의 절대 경로다.
AgentFileState ReadAgentFileState(platform::FileSystem& files, Allocator& allocator,
                                  const AgentChatFileChange& change, StringView project) noexcept;

// 앞 내용으로 되돌린다. reapplies면 거꾸로 에이전트가 쓴 내용으로 바꾼다. 돌려주는 것은 끝난 뒤의
// 상태다. 되돌릴 수 없는 상태면 아무것도 쓰지 않고 그 상태를 준다. 오류: 쓰기와 할당 실패(파일은
// 그대로다).
//
// 사용 예:
//   auto state = RevertAgentFile(files, allocator, change, project, false);
//   if (state && state.Value() == AgentFileState::Reverted) { ... }
Result<AgentFileState> RevertAgentFile(platform::FileSystem& files, Allocator& allocator,
                                       const AgentChatFileChange& change, StringView project,
                                       bool reapplies) noexcept;

} // namespace rocks::editor
