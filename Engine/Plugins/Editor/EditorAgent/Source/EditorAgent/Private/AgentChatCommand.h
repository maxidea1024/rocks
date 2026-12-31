#pragma once

#include "AgentChatProgram.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 대화 창이 띄울 에이전트 프로그램 하나와 대화를 여는 데 필요한 것이다.
struct AgentChatCommand {
    explicit AgentChatCommand(Allocator& allocator) noexcept
        : program(allocator), directory(allocator), arguments(allocator), found(allocator),
          shown(allocator), bridge(allocator), session(allocator), token(allocator),
          introduction(allocator) {
    }

    // 참이면 Agent Client Protocol, 거짓이면 Claude Code의 stream-json으로 말한다.
    bool acp = false;
    // 아무것도 묻지 않고 띄운다. 띄울 때만 정할 수 있다.
    bool bypass = false;
    // 이 에디터의 프로세스 ID다.
    uint32 editorProcess = 0;
    // 띄울 파일이다. 셸을 거치면 셸이다.
    String program;
    // 프로그램의 현재 디렉터리다(절대 경로).
    String directory;
    Array<String> arguments;
    // 실제로 도는 에이전트 프로그램이다. 허락의 열쇠가 된다.
    String found;
    // 허락을 물을 때 보이는 글이다. 사용자가 적은 인자까지 있다. Claude Code의 인자는 에디터가
    // 정하므로 없다.
    String shown;
    // 에디터와 잇는 프로그램(RocksAgent)이다.
    String bridge;
    // 이어 갈 대화다. 비면 새 대화다.
    String session;
    // 이 프로그램의 연결을 대화와 잇는 난수다. 프로그램과 함께 버린다.
    String token;
    // 새 대화의 첫 말 앞에 붙일 글이다. 지시문을 따로 받지 않는 규격에서만 쓴다.
    String introduction;
};

struct AgentChatCommandArgs {
    // ACP 에이전트를 띄우는 명령줄이다. 비면 Claude Code다.
    StringView commandLine{};
    StringView bridge{};
    StringView directory{};
    // 사용자가 설정에 적은 지시다.
    StringView instructions{};
    uint32 editorProcess = 0;
    // 참이면 파일을 고치거나 명령을 돌리는 도구를 주지 않는다. Claude Code에만 듣는다.
    bool levelOnly = false;
};

// 에이전트를 띄우는 명령을 짓는다. command의 session, token, bypass는 부르기 전에 채운다.
//
// 실패: 에이전트가 설치되어 있지 않으면 NotFound, 빈 명령줄이나 cmd로 넘길 수 없는 글자가 든
// 명령줄은 InvalidArgument, 그 밖은 할당 오류다.
//
// Claude Code에는 프로젝트 폴더의 설정을 읽지 않게 한다. 연 프로젝트가 에디터를 통해 프로그램을
// 실행하게 두지 않기 위해서다. 허락은 모두 에디터로 물어 온다.
//
// 명령줄은 빈칸으로 나누고 큰따옴표로 묶는다. 셸 문법은 쓸 수 없다. Windows에서는 PATH에서 찾은
// 파일을 절대 경로로 띄운다. npm 프로그램은 배치 파일이라 cmd를 거친다. macOS와 Linux에서는
// 로그인 셸을 거친다(창으로 띄운 에디터는 셸의 PATH를 받지 못한다).
//
// 사용 예:
//   AgentChatCommand command(allocator);
//   auto built = BuildAgentChatCommand({.commandLine = "gemini --acp", .bridge = bridge,
//                                       .directory = project,
//                                       .editorProcess = platform::CurrentProcessId()},
//                                      places, command);
Result<void> BuildAgentChatCommand(const AgentChatCommandArgs& args,
                                   const AgentChatProgramPlaces& places,
                                   AgentChatCommand& command) noexcept;

// commandLine의 첫 낱말이 부를 프로그램을 찾는다(비면 Claude Code). 설치되어 있는지 보이는 데 쓴다.
// macOS와 Linux의 명령줄은 셸만 알므로 이름을 그대로 돌려준다. 오류는 위와 같다.
Result<void> FindAgentOfCommandLine(StringView commandLine, StringView project,
                                    const AgentChatProgramPlaces& places, String& out) noexcept;

// 명령줄의 첫 낱말, 곧 프로그램의 이름이나 경로다. 오류는 BuildAgentChatCommand와 같다.
Result<void> ReadAgentProgramName(StringView commandLine, String& out) noexcept;

// 연결 프로그램에 줄 인자를 배열로 쓴다. 첫 오류는 JsonWriter가 기억한다.
Result<void> WriteAgentChatBridgeArguments(uint32 editorProcess, StringView token,
                                           JsonWriter& json) noexcept;

} // namespace rocks::editor
