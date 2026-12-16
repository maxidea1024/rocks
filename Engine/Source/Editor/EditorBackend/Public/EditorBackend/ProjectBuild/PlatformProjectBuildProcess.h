#pragma once

#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <Platform/Process.h>

namespace rocks::editor {

// platform::Process로 빌드 도구를 돌리는 ProjectBuildProcess다(Docs/Design/RocksStrata 30.4절 7
// ST7d2): 입력 Pipe(정상 취소 신호 — RequestStop이 닫는다), 출력 Pipe, 오류를 출력에 합침, 우선순위
// Normal. 소멸은 돌던 자식과 자손을
// 끝낸다(platform::Process 수명 계약). 자식이 끝난 뒤 다시 Start하면 앞 자식의 남은 자손을 끝내고
// 새로 시작한다.
class ROCKS_EDITORBACKEND_API PlatformProjectBuildProcess final : public ProjectBuildProcess {
public:
    // 인자 수 상한이다(ProjectRebuild가 쓰는 인자보다 넉넉하다).
    static constexpr usize MaxArguments = 16;

    platform::FileStatus Start(StringView tool, Span<const StringView> arguments) noexcept override;
    platform::FileTransfer ReadOutput(Span<char> buffer) noexcept override;
    bool TryGetExit(ProjectBuildExit& exit) noexcept override;
    void RequestStop() noexcept override;
    bool WaitForExit(uint32 milliseconds) noexcept override;
    void Terminate() noexcept override;

private:
    platform::Process process_;
};

} // namespace rocks::editor
