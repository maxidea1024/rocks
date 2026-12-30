#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::source_code {

// Launch가 띄운 결과다.
struct SourceLaunch {
    // 띄운 앱이 편집기의 부모 job에 남았는가다(platform::DetachedProcess::boundToParentJob —
    // breakaway를 허용하지 않는 job 안에서 편집기가 시작됨). 참이면 그 job이 닫힐 때 앱도 끝난다.
    bool boundToParentJob = false;
};

// 실행 중인 Visual Studio에 열기를 맡긴 결과다(실패가 아닌 인스턴스 상태 — 32.125절 d2-D4).
enum class VisualStudioOpen : uint8 {
    // 파일을 열고 줄·열로 옮겼다.
    Opened,
    // 파일은 열었지만 줄 이동이 두 방법(MoveToLineAndOffset·GotoLine) 모두 실패했다.
    OpenedWithoutLine,
    // 실행 중 객체 표(ROT)에 Visual Studio가 없다(띄운 직후 등록 전 포함).
    NoInstance,
    // 인스턴스가 바쁘거나 아직 준비되지 않았다(호출 거절, 주 창·연 창의 문서·선택이 아직 없음).
    Busy,
};

// 원천 편집기를 찾고 띄우는 OS 쪽 일이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·
// 32.125절 d2-D1 — UE ISourceCodeAccessor의 실행 부분). 편집기 셸의 SourceCodeAccess 서비스가
// 설정을 읽고 인자를 만든 뒤 이 인터페이스로 실행한다. 진짜는 PlatformSourceCodeLauncher이고
// 시험은 가짜를 넣는다. 로그는 남기지 않는다(실패는 부르는 쪽이 Warning과 알림으로 알린다).
//
// 사용 예:
//   PlatformSourceCodeLauncher launcher(allocator);
//   String code(allocator);
//   if (launcher.CheckSourceFile(path) && launcher.FindVisualStudioCode(code)) {
//       const StringView arguments[] = {"C:/Game", "-g", "C:/Game/Scripts/Main.sparks:12:1"};
//       (void)launcher.Launch(code.View(), arguments);
//   }
class SourceCodeLauncher {
public:
    virtual ~SourceCodeLauncher() = default;

    // path가 열 수 있는 원천 파일인지 본다(편집기는 없는 경로에 빈 탭을 열기 때문에 먼저 본다).
    // 오류: 빈 경로·잘못된 경로·폴더·장치 InvalidArgument, 없음 NotFound, 그 밖은 파일 시스템의
    // 원인(FileErrorCode).
    virtual Result<void> CheckSourceFile(StringView path) noexcept = 0;

    // 설치된 Visual Studio Code 실행 파일의 전체 경로를 executable에 담는다(UE
    // FVisualStudioCodeSourceCodeAccessor::RefreshAvailability). 오류: 설치되지 않음·등록된 파일이
    // 없음 NotFound, 찾는 방법이 없는 플랫폼 Unsupported, 담기 실패 OutOfMemory.
    virtual Result<void> FindVisualStudioCode(String& executable) noexcept = 0;

    // 설치된 최신 Visual Studio의 devenv 전체 경로를 devenv에 담는다(vswhere `-latest -property
    // productPath` — 정식판만, Preview는 찾지 않는다). vswhere를 최대 10 s 동기로 기다리므로 이
    // 스레드가 멈춘다. 오류: vswhere 없음·출력 없음·파일 없음 NotFound, 10 s 안에 끝나지
    // 않음(vswhere를 끝낸다 — 컴퓨터가 바쁠 때이며 다시 부르면 될 수 있다) NotReady, vswhere의 실패
    // 종료 DependencyFailed, 지원하지 않는 플랫폼 Unsupported, 담기 실패 OutOfMemory.
    virtual Result<void> FindVisualStudio(String& devenv) noexcept = 0;

    // 실행 중인 Visual Studio에서 path를 열고 line·column(1부터)으로 옮긴다(UE
    // OpenVisualStudioFilesInternalViaDTE). 열린 솔루션 폴더가 path를 담는 인스턴스를 먼저 쓰고,
    // 없으면 첫 인스턴스다. 줄 이동은 OpenFile이 돌려준 창의 문서에서 한다(그 사이 다른 탭이
    // 활성이 되어도 요청한 파일). 인스턴스 상태는 값(VisualStudioOpen)이다. 오류: 빈 경로·폴더
    // InvalidArgument, 없는 파일 NotFound(둘은 COM 전에 본다), 그 밖의 COM 실패 DependencyFailed,
    // 지원하지 않는 플랫폼 Unsupported. 다른 프로세스를 부르므로 Visual Studio가 응답할 때까지
    // 이 스레드가 멈춘다(바쁜 Visual Studio는 호출을 거절해 Busy로 돌아온다).
    virtual Result<VisualStudioOpen> OpenInRunningVisualStudio(StringView path, uint32 line,
                                                               uint32 column) noexcept = 0;

    // executable을 arguments로 부모 수명에 묶이지 않게 띄운다(platform::LaunchDetachedProcess).
    // 오류: 빈 실행 파일·인자가 너무 많음 InvalidArgument, 그 밖은 실행 함수의 원인(FileErrorCode).
    virtual Result<SourceLaunch> Launch(StringView executable,
                                        Span<const StringView> arguments) noexcept = 0;

    // path를 OS가 그 형식에 연결한 앱으로 연다(platform::OpenFileWithDefaultApp — 줄로 옮기지
    // 않는다). 셸 `open` 동사라 실행 형식(.bat·.cmd·.js·.vbs·.lnk 등)은 열지 않고 실행한다. 원천
    // 파일 경로만 넘긴다. 오류: 빈 경로·제어 문자 InvalidArgument, 없는 파일·연결된 앱 없음
    // NotFound, 폴더 InvalidArgument, 지원하지 않는 플랫폼 Unsupported, 그 밖 DependencyFailed.
    virtual Result<void> OpenWithDefaultApp(StringView path) noexcept = 0;
};

// 이 플랫폼의 진짜 실행기다. Windows는 레지스트리 HKCU, 없으면 HKLM의
// SOFTWARE\Classes\Applications\Code.exe\shell\open\command 기본 값에서 VS Code를, vswhere로
// Visual Studio를 찾고, 실행 중인 Visual Studio는 COM(ROT의 DTE)으로 부른다. macOS는 bundle
// identifier com.microsoft.VSCode로 VS Code를 찾는다. 다른 플랫폼의 찾기와 Windows 밖의 Visual
// Studio는 Unsupported다(Linux는 플랫폼 층이 생길 때). 상태가 없어 아무 스레드에서나 만들 수 있다.
// allocator는 레지스트리 값·vswhere 출력을 읽는 임시 버퍼에 쓰고 이 객체보다 오래 살아야 한다.
class ROCKS_SOURCECODEACCESS_API PlatformSourceCodeLauncher final : public SourceCodeLauncher {
public:
    // Launch가 넘길 수 있는 인자 수의 상한이다(VS Code 줄 열기는 셋을 쓴다).
    static constexpr usize MaxArguments = 8;

    explicit PlatformSourceCodeLauncher(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    Result<void> CheckSourceFile(StringView path) noexcept override;
    Result<void> FindVisualStudioCode(String& executable) noexcept override;
    Result<void> FindVisualStudio(String& devenv) noexcept override;
    Result<VisualStudioOpen> OpenInRunningVisualStudio(StringView path, uint32 line,
                                                       uint32 column) noexcept override;
    Result<SourceLaunch> Launch(StringView executable,
                                Span<const StringView> arguments) noexcept override;
    Result<void> OpenWithDefaultApp(StringView path) noexcept override;

private:
    Allocator* allocator_;
};

namespace detail {

// 레지스트리 열기 명령(`"<실행 파일>" "%1"`)에서 따옴표 안 첫 값을 executable로 준다(UE 정규식
// `"(.*)" ".*"` 대응). 따옴표로 시작하지 않거나 닫는 따옴표가 없거나 그 사이가 비면 거짓이다.
// executable은 command의 일부를 빌린다.
ROCKS_SOURCECODEACCESS_API bool ReadVisualStudioCodeCommand(StringView command,
                                                            StringView& executable) noexcept;

// vswhere 출력의 첫 줄(앞뒤 공백과 끝 CR을 뗀)을 path로 준다. 첫 줄이 비면 거짓이다. path는
// output의 일부를 빌린다.
ROCKS_SOURCECODEACCESS_API bool ReadVswhereFirstLine(StringView output, StringView& path) noexcept;

// path가 folder 안(바로 아래나 그 아래)에 있는가다. ASCII 대소문자를 무시하고 `/`·`\`를 같게
// 본다. folder 끝의 구분자는 있어도 없어도 같다. 빈 folder는 거짓이다.
ROCKS_SOURCECODEACCESS_API bool IsPathInFolder(StringView folder, StringView path) noexcept;

} // namespace detail

} // namespace rocks::source_code
