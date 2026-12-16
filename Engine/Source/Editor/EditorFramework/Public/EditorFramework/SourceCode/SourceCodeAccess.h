#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::source_code {

class SourceCodeLauncher;

} // namespace rocks::source_code

namespace rocks::editor {

class EditorNotifications;

// 셸의 원천 열기 서비스다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2 — UE
// FSourceCodeNavigation·ISourceCodeAccessor::OpenFileAtLine). 편집기 설정 `Source Code Editor`
// (SourceCodeAccessSettings::editor)가 고른 앱으로 원천 파일을 연다.
// - Visual Studio Code: `<프로젝트 폴더> -g <경로>:<줄>:<열>`로 띄운다(UE와 같다 — 줄·열 0은 1).
// - Visual Studio: 다음 단계(EI6f4d2 DTE)까지 Unsupported다.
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
    // 오류: 빈 경로 InvalidArgument, 편집기를 찾지 못함·없는 파일 NotFound, 지원하지 않는 편집기·
    // 플랫폼 Unsupported, 그 밖은 실행기의 원인. 모든 실패는 Warning과 알림을 남긴다.
    Result<void> OpenFileAtLine(StringView path, uint32 line, uint32 column) noexcept;

private:
    Allocator& allocator_;
    source_code::SourceCodeLauncher& launcher_;
    const config::ConfigContext* settings_;
    EditorNotifications& notifications_;
    String projectDirectory_;
};

} // namespace rocks::editor
