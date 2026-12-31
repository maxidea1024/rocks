#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 대화 창이 띄울 에이전트 프로그램 하나와 대화를 여는 데 필요한 것이다.
struct AgentChatCommand {
    explicit AgentChatCommand(Allocator& allocator) noexcept
        : program(allocator), directory(allocator), arguments(allocator), bridge(allocator),
          session(allocator) {
    }

    // 참이면 Agent Client Protocol, 거짓이면 Claude Code의 stream-json으로 말한다.
    bool acp = false;
    // 이 에디터의 프로세스 ID다.
    uint32 editorProcess = 0;
    String program;
    // 프로그램의 현재 디렉터리다(절대 경로).
    String directory;
    Array<String> arguments;
    // 에디터와 잇는 프로그램(RocksAgent)이다.
    String bridge;
    // 이어 갈 대화다. 비면 새 대화다.
    String session;
};

struct AgentChatCommandArgs {
    // ACP 에이전트를 띄우는 명령줄이다. 비면 Claude Code다.
    StringView commandLine{};
    // Claude Code 실행 파일이다. 비면 셸이 PATH에서 찾는다.
    StringView claude{};
    StringView bridge{};
    StringView directory{};
    uint32 editorProcess = 0;
    StringView session{};
};

// 에이전트를 띄우는 명령을 짓는다. 실패는 할당 오류와 빈 명령줄(InvalidArgument)이다.
//
// Claude Code: 내장 도구는 읽기 셋만 준다. 레벨은 에디터의 도구로만 고치고 디스크에는 쓰지 못한다.
// 프로젝트 폴더의 설정은 읽지 않는다. 연 프로젝트가 에디터를 통해 프로그램을 실행하게 두지 않기
// 위해서다.
//
// 명령줄: 사용자의 셸을 거쳐 띄운다. 창으로 띄운 에디터는 셸의 PATH를 받지 못하고 Windows의 npm
// 프로그램은 배치 파일이라 바로 띄울 수 없다. 빈칸으로 나누고 큰따옴표로 묶는다. 셸 문법은 쓸 수
// 없다.
//
// 사용 예:
//   AgentChatCommand command(allocator);
//   auto built = BuildAgentChatCommand({.commandLine = "gemini --acp", .bridge = bridge,
//                                       .directory = project,
//                                       .editorProcess = platform::CurrentProcessId()}, command);
Result<void> BuildAgentChatCommand(const AgentChatCommandArgs& args,
                                   AgentChatCommand& command) noexcept;

// 설치된 Claude Code를 알려진 설치 자리에서 찾아 out에 NUL로 끝내 쓴다. 없으면 거짓이다.
bool FindAgentChatProgram(char* out, usize capacity) noexcept;

} // namespace rocks::editor
