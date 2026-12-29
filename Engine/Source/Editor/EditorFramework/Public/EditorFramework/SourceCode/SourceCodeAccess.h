#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::source_code {

class SourceCodeLauncher;
struct SourceLaunch;

} // namespace rocks::source_code

namespace rocks::editor {

class EditorNotifications;
enum class SourceCodeEditor : uint8;

// 셸의 원천 열기 서비스다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·32.125절 d2-D2 —
// UE FSourceCodeNavigation·ISourceCodeAccessor::OpenFileAtLine). 편집기 설정 `Source Code Editor`
// (SourceCodeAccessSettings::editor)가 고른 앱으로 원천 파일을 연다. 먼저 파일이 있는지 본다(없는
// 경로에 빈 탭을 열지 않는다).
// - Visual Studio Code: `<프로젝트 폴더> -g <경로>:<줄>:<열>`로 띄운다(UE와 같다 — 줄·열 0은 1).
// - Visual Studio: 실행 중인 인스턴스(DTE)에서 열고 옮긴다. 바쁘면 대기 열기를 두고, 없으면
//   `devenv /Edit <경로>`로 띄운 뒤 대기 열기를 둔다. 대기 열기는 Tick이 0.5 s마다 다시 해 보고,
//   30 s 안에 되지 않으면 Warning만 남긴다(파일은 /Edit로 열려 있다).
// - System Default: OS가 그 형식에 연결한 앱으로 연다(줄로 옮기지 않는다).
// 실패하면 Warning 한 줄(경로·편집기·원인)과 Fail 알림 `Could not open {Path} in {Editor}`(Show Log
// 링크)를 남긴다. 다른 편집기로 넘어가지 않는다.
//
// 사용 예(Message Log 행 두 번 누르기):
//   (void)context.sourceCode->OpenFileAtLine("C:/Game/Scripts/Main.sparks", 12, 5);
//
// 수명: 셸 실행 수명 객체다. launcher·settings·notifications는 이 객체보다 오래 산다. settings가
// null이면 기본값(VS Code)이다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API SourceCodeAccess {
public:
    SourceCodeAccess(Allocator& allocator, source_code::SourceCodeLauncher& launcher,
                     const config::ConfigContext* settings,
                     EditorNotifications& notifications) noexcept;

    SourceCodeAccess(const SourceCodeAccess&) = delete;
    SourceCodeAccess& operator=(const SourceCodeAccess&) = delete;

    // VS Code 첫 인자로 넘길 프로젝트 폴더를 둔다(복사한다). 비우면 첫 인자 없이 `-g`부터다. 오류:
    // 할당 실패(그때 폴더는 빈다).
    Result<void> SetProjectDirectory(StringView directory) noexcept;

    // path를 설정한 편집기로 열고 line·column(1부터, 0은 1)으로 옮긴다. 설정은 열 때마다 읽는다.
    // 앞서 둔 대기 열기는 지운다(새 열기가 바꾼다). Visual Studio가 바쁘거나 막 띄웠으면 대기
    // 열기를 두고 성공이다. 오류: 빈 경로·폴더 InvalidArgument, 편집기를 찾지 못함·없는 파일
    // NotFound, 지원하지 않는 플랫폼 Unsupported, 그 밖은 실행기의 원인. 모든 실패는 Warning과
    // 알림을 남긴다.
    Result<void> OpenFileAtLine(StringView path, uint32 line, uint32 column) noexcept;

    // 지금 설정한 편집기다. 부를 때마다 설정을 읽는다.
    SourceCodeEditor Editor() const noexcept;

    // Visual Studio Code의 확장이 받는 `vscode://` 주소를 연다. path는 그 주소가 다루는 원천
    // 파일이다. 먼저 있는지 보고, 실패 알림에 쓴다. 어느 창이 받을지는 정하지 못한다. 마지막에 쓴
    // 창이 받으므로 확장이 맞는 창으로 넘긴다(Docs/Design/LevelScript 4.8절 "창 고르기"). 확장이
    // 한 일은 돌아오지 않는다. 설정한 편집기와 상관없이 VS Code로 연다. 부르는 쪽이 Editor()를 먼저
    // 본다. 오류와 알림은 OpenFileAtLine과 같고, `vscode://`로 시작하지 않는 url은
    // InvalidArgument다.
    Result<void> OpenVisualStudioCodeUrl(StringView url, StringView path) noexcept;

    // SetProjectDirectory로 둔 폴더다. VS Code는 이 폴더를 연 창에서 파일을 연다. 없으면 빈 글자다.
    StringView ProjectDirectory() const noexcept {
        return projectDirectory_.View();
    }

    // 대기 열기를 돌린다(셸 프레임 갱신이 단조 초로 부른다). 열기 뒤 첫 Tick이 시작 시각을 잡고,
    // 그 뒤 0.5 s마다 실행 중인 Visual Studio에서 다시 열어 본다. 되면 지운다. 시작에서 30 s가
    // 지나거나 실행기가 실패하면 Warning을 남기고 지운다(알림은 없다).
    void Tick(double nowSeconds) noexcept;

    // 대기 열기가 있는가다(셸이 유휴 대기를 줄여 Tick이 오게 한다).
    bool HasPendingOpen() const noexcept {
        return pending_;
    }

    // 대기 열기의 재시도 간격과 상한이다(32.125절 d2-D2).
    static constexpr double PendingRetrySeconds = 0.5;
    static constexpr double PendingTimeoutSeconds = 30.0;

private:
    void ReportFailure(StringView path, SourceCodeEditor editor, ErrorCode error) noexcept;
    Result<void> LaunchVisualStudioCode(Span<const StringView> arguments) noexcept;
    Result<void> OpenInVisualStudioCode(StringView path, uint32 line, uint32 column) noexcept;
    Result<void> OpenInVisualStudio(StringView path, uint32 line, uint32 column) noexcept;
    Result<void> SetPendingOpen(StringView path, uint32 line, uint32 column) noexcept;
    void ClearPendingOpen() noexcept;
    void NoteOpenedWithoutLine(StringView path, uint32 line) noexcept;
    void NoteLaunch(const source_code::SourceLaunch& launched, StringView editor) noexcept;

    Allocator& allocator_;
    source_code::SourceCodeLauncher& launcher_;
    const config::ConfigContext* settings_;
    EditorNotifications& notifications_;
    String projectDirectory_;
    // 대기 열기(Visual Studio)다. 하나만 둔다.
    String pendingPath_;
    uint32 pendingLine_ = 0;
    uint32 pendingColumn_ = 0;
    bool pending_ = false;
    // 시작 시각을 잡았는가다(열기 뒤 첫 Tick).
    bool pendingTimed_ = false;
    double pendingStartSeconds_ = 0.0;
    double pendingAttemptSeconds_ = 0.0;
    // 부모 job에 묶인 실행을 이미 알렸는가다(셸 수명에 한 번).
    bool jobWarned_ = false;
};

} // namespace rocks::editor
