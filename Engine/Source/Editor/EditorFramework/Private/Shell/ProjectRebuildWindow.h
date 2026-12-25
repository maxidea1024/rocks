#pragma once

#include "ProjectRebuildPrompt.h"
#include "ProjectRebuildToolGate.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/ProjectBuild/PlatformProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/SdkBuildTool.h>
#include <EditorShellApi/EditorShell.h>

namespace rocks::ui {
class CustomDialog;
class Element;
class TextLabel;
class TextShaper;
class UiWindow;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class ShellSparksSave;

// 게임 모듈을 붙이지 못한 프로젝트의 다시 빌드 창이다(Docs/Design/RocksStrata 30.4절 7 ST7d3 —
// STD124, UE FModuleManager의 "Missing Modules" 대화상자). 주 창 위 모달 CustomDialog로 까닭·빌드가
// 만들 모듈 목록·진행 줄과 단추(Rebuild / Open Without Game Modules / Quit, 빌드 중에는 Cancel)를
// 보인다.
//
// - Rebuild: SDK 빌드 도구로 프로젝트 Editor 타깃을 빌드한다(ProjectRebuild — 출력은
//   LogProjectBuild로 Output Log에 간다). 성공하면 이 실행 파일을 원래 인자 그대로 분리 실행으로
//   띄우고(LaunchDetachedProcess) 셸 닫기를 요청한다(종료 0). 실패·취소면 창에 남아 까닭을 보인다.
// - Open Without Game Modules·창 X: 창을 닫고 엔진 전용으로 계속한다(상태 표시줄 "Game modules not
//   loaded"). 빌드 중 X는 빌드를 취소한다.
// - Quit: 셸 닫기를 요청하고 ExitCode가 ShellProjectModulesIncompatibleExitCode(13)다.
//
// 스레드: 셸 UI 스레드에서만 쓴다. 창 재료(anchor·primary·statusText)는 이 객체보다 오래 산다.
//
// 사용 예(셸):
// 한 번에 도구 하나다(ScriptRuntime 35장 32.97절 b-D7): Sparks 저장 compile이 있으면 Rebuild가
// 그것을 붙잡고(HoldForRebuild — 돌던 compile 취소) compile 도구가 끝난 것을 본 뒤 빌드 도구를
// 시작한다(그동안 Building에 "Waiting for the Sparks compile to stop..."). 빌드가 끝나거나 시작하지
// 못하거나 기다리는 중 취소·창 닫힘이면 놓는다.
//
//   ProjectRebuildWindow rebuild(allocator, shaper, args.projectRebuild);
//   rebuild.Attach(*content.root, *primary, content.statusText.Get());
//   // 프레임 갱신마다: rebuild.Tick();
//   // Run 뒤: if (rebuild.ExitCode() != 0) { return rebuild.ExitCode(); }
class ProjectRebuildWindow final : private ProjectRebuildListener {
public:
    // 내용 글의 줄바꿈 폭이다(UE 대화상자 본문 폭과 비슷하게).
    static constexpr float WrapWidth = 560.0f;
    // 글이 창 가장자리에 붙지 않게 두는 둘레 여백이다.
    static constexpr Vec4 ContentPadding{8.0f, 4.0f, 8.0f, 0.0f};

    // executablePath(이 실행 파일)로 SDK 빌드 도구를 찾는다(없으면 Rebuild가 꺼지고 Info 한 줄).
    // 빌드가 성공하면 같은 실행 파일을 launchArguments로 다시 띄운다.
    ProjectRebuildWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                         const ShellProjectRebuild& input, StringView executablePath,
                         Span<const StringView> launchArguments) noexcept;
    ~ProjectRebuildWindow() noexcept override;

    ProjectRebuildWindow(const ProjectRebuildWindow&) = delete;
    ProjectRebuildWindow& operator=(const ProjectRebuildWindow&) = delete;

    // 창을 열 자리(주 창 안 요소), 닫기를 요청할 주 창, 상태 표시줄 글(없으면 null)을 단다.
    void Attach(ui::Element& anchor, ui::UiWindow& primary, ui::TextLabel* statusText) noexcept;

    // Sparks 저장 compile을 단다(없으면 null). 이 객체보다 오래 산다.
    void SetSparksSave(ShellSparksSave* save) noexcept {
        toolGate_.SetSave(save);
    }

    // 프레임 갱신이다: 아직 열지 않았으면 창을 열고(실패는 Error 한 줄 — 엔진 전용으로 계속),
    // 빌드 중이면 출력을 당기고 끝을 처리한다.
    void Tick() noexcept;

    // 셸 종료 코드다(Quit이면 13, 그 밖 0).
    int32 ExitCode() const noexcept {
        return exitCode_;
    }

    // 창을 연다(Tick이 처음 부른다 — self-test는 직접). 이미 열었으면 AlreadyExists다.
    Result<void> Open() noexcept;

    // 열린 창을 엔진 전용 고르기로 닫는다(Open Without Game Modules — self-test 정리).
    void Dismiss() noexcept;

    // self-test가 보는 상태다.
    ProjectRebuildPhase Phase() const noexcept {
        return phase_;
    }

    bool ToolAvailable() const noexcept {
        return toolAvailable_;
    }

    // 목록에 보인 모듈 이름 줄 수와 "and N more" 줄이 있는지다.
    usize ModuleLineCount() const noexcept {
        return moduleLineCount_;
    }

    bool HasMoreModulesLine() const noexcept {
        return hasMoreLine_;
    }

    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

    // 지금 단추 상태다(창 단추 순서).
    ProjectRebuildButtons Buttons() const noexcept {
        return ProjectRebuildPrompt::Buttons(phase_, toolAvailable_);
    }

    // 창 단추 번호다.
    static constexpr usize RebuildButton = 0;
    static constexpr usize OpenWithoutButton = 1;
    static constexpr usize QuitButton = 2;
    static constexpr usize CancelButton = 3;

private:
    void OnOutputLine(StringView line, bool truncated) noexcept override;
    void OnFinished(const ProjectRebuild& rebuild) noexcept override;

    Result<SharedPtr<ui::Element>> BuildContent() noexcept;
    Result<SharedPtr<ui::TextLabel>> AddLine(ui::VerticalStack& column, const Text& text,
                                             bool subdued, float gapBefore) noexcept;
    void StartRebuild() noexcept;
    // 빌드 도구를 시작한다(저장 compile 도구가 끝난 뒤). 시작하지 못하면 Prompt로 돌아간다.
    void LaunchTool() noexcept;
    void CancelRebuild() noexcept;
    void ContinueWithoutModules() noexcept;
    void Quit() noexcept;
    void HandleClosed(int32 result) noexcept;
    void Relaunch() noexcept;
    void RequestShellClose() noexcept;
    // 단계를 바꾸고 창 단추를 맞춘다(ChangePhase).
    void SetPhase(ProjectRebuildPhase phase) noexcept;
    // 단계를 바꾸는 유일한 자리다(저장 compile 붙잡기가 단계를 본다 — 32.98절 c-D8).
    void ChangePhase(ProjectRebuildPhase phase) noexcept;
    void SetStatusLine(const Text& text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ShellProjectRebuild input_;
    // 다시 띄울 이 실행 파일과 원래 인자다(EditorShellArgs — 셸 수명 동안 산다).
    StringView executablePath_;
    Span<const StringView> launchArguments_;
    SdkBuildTool tool_;
    bool toolAvailable_ = false;
    PlatformProjectBuildProcess process_;
    ProjectRebuild rebuild_;
    // 저장 compile과 빌드 도구를 하나씩 쓰게 한다(b-D7).
    ProjectRebuildToolGate toolGate_;
    ui::Element* anchor_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    ui::TextLabel* statusText_ = nullptr;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::TextLabel> statusLine_;
    ProjectRebuildPhase phase_ = ProjectRebuildPhase::Prompt;
    int32 exitCode_ = 0;
    usize moduleLineCount_ = 0;
    bool hasMoreLine_ = false;
    bool opened_ = false;
    // 창을 이 객체가 닫는 중이다(닫힘 콜백을 X로 보지 않는다).
    bool closingByChoice_ = false;
    // 이번 Pump에서 새 출력 줄이 왔다(Tick이 진행 줄을 한 번만 바꾼다).
    bool lineChanged_ = false;
};

} // namespace rocks::editor
