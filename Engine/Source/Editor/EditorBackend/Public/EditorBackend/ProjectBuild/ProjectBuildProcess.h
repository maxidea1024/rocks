#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks::editor {

// 빌드 도구 자식 프로세스의 끝이다.
struct ProjectBuildExit {
    // 스스로 끝났는가다(거짓이면 강제 종료·신호로 끝났다).
    bool exited = false;
    // exited면 종료 코드다.
    uint32 code = 0;
};

// ProjectRebuild가 돌리는 빌드 도구 프로세스다(Docs/Design/RocksStrata 30.4절 7 ST7d2). 진짜 구현은
// PlatformProjectBuildProcess이고 시험은 가짜를 쓴다. 모두 한 스레드(셸 UI 스레드)에서 부른다.
// WaitForExit 밖의 호출은 기다리지 않는다.
class ProjectBuildProcess {
public:
    virtual ~ProjectBuildProcess() = default;

    // tool을 arguments로 시작한다. 표준 출력과 오류를 한 스트림으로 읽을 수 있어야 한다. 이미 돌고
    // 있으면 AlreadyOpen이다. 그 밖의 실패는 OS 원인이다.
    virtual platform::FileStatus Start(StringView tool,
                                       Span<const StringView> arguments) noexcept = 0;

    // 지금 읽을 수 있는 출력을 buffer에 읽는다(기다리지 않는다). 데이터가 있으면 Success와 1 byte
    // 이상, 아직 없으면 NoProgress와 0, 모든 쓰는 쪽이 닫혔으면 EndOfFile과 0이다.
    virtual platform::FileTransfer ReadOutput(Span<char> buffer) noexcept = 0;

    // 끝났으면 true와 exit다(기다리지 않는다).
    virtual bool TryGetExit(ProjectBuildExit& exit) noexcept = 0;

    // 자식에게 정상 취소를 알린다: 입력 pipe를 닫는다(러너 `--cancel-signal stdin` — ScriptRuntime
    // 32.122절 M1). 자식은 하던 도구가 끝나기를 기다린 뒤 끝난다(끝은 TryGetExit로 본다). 이미
    // 알렸으면 할 일이 없다.
    virtual void RequestStop() noexcept = 0;

    // 자식이 끝날 때까지 최대 milliseconds 기다린다. 끝났으면 true다(그 뒤 TryGetExit가 끝을 준다).
    // 셸이 닫힐 때만 쓴다(ProjectRebuild::WaitToFinish).
    virtual bool WaitForExit(uint32 milliseconds) noexcept = 0;

    // 자식과 자손을 강제 종료한다(끝은 TryGetExit로 본다). 출력을 읽지 못할 때와 셸이 닫힐 때
    // 기다림이 다한 뒤만 쓴다 — 잠금을 쥔 도구를 죽일 수 있다.
    virtual void Terminate() noexcept = 0;
};

} // namespace rocks::editor
