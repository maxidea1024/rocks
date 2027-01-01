#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에이전트 프로그램을 찾을 곳이다. 시험은 직접 채운다.
struct AgentChatProgramPlaces {
    explicit AgentChatProgramPlaces(Allocator& allocator) noexcept
        : path(allocator), home(allocator), cache(allocator), system(allocator) {
    }

    // 이 PC의 값으로 채운다. 없는 값은 비운다. 실패는 할당 오류다.
    Result<void> ReadFromSystem() noexcept;

    // PATH 환경 변수다.
    String path;
    String home;
    // 사용자의 캐시 폴더다(Windows의 Local AppData).
    String cache;
    // Windows 폴더다. Windows에서만 쓴다.
    String system;
};

// Windows에서 name(예: "npx")을 PATH에서 찾아 절대 경로를 out에 쓴다. 절대 경로로 적은 name은 그
// 파일이다.
//
// 셸에 찾기를 맡기지 않는 까닭: cmd는 지금 폴더를 PATH보다 먼저 보므로, 연 프로젝트에 놓인 가짜
// npx.cmd가 실행된다. 그래서 PATH의 상대 경로 항목과 project 안의 파일도 건너뛴다.
//
// 없으면 NotFound, 상대 경로로 적은 name은 InvalidArgument다.
Result<void> FindAgentChatProgram(StringView name, StringView project,
                                  const AgentChatProgramPlaces& places, String& out) noexcept;

// 설치된 Claude Code를 찾는다: PATH, 설치 프로그램의 자리, npm 패키지, 코드 편집기의 확장 순서다.
// 없으면 NotFound다. macOS와 Linux에서 셸만 아는 자리에 있으면 역시 NotFound다.
Result<void> FindClaudeCode(StringView project, const AgentChatProgramPlaces& places,
                            String& out) noexcept;

// FindClaudeCode가 PATH 다음에 보는 파일들을 그 순서로 한 줄에 하나씩 쓴다. 코드 편집기의 확장은
// 편집기의 폴더만 쓴다. 첫 오류는 out이 기억한다.
void WriteClaudeCodePlaces(const AgentChatProgramPlaces& places, StringBuilderBase& out) noexcept;

// 배치 파일인지다. cmd를 거쳐야 띄울 수 있다.
bool IsAgentBatchFile(StringView path) noexcept;

} // namespace rocks::editor
