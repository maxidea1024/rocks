#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::source_code {

// 원천 편집기를 찾고 띄우는 OS 쪽 일이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2 —
// UE ISourceCodeAccessor의 실행 부분). 편집기 셸의 SourceCodeAccess 서비스가 설정을 읽고 인자를
// 만든 뒤 이 인터페이스로 실행한다. 진짜는 PlatformSourceCodeLauncher이고 시험은 가짜를 넣는다.
// 로그는 남기지 않는다(실패는 부르는 쪽이 Warning과 알림으로 알린다).
//
// 사용 예:
//   PlatformSourceCodeLauncher launcher;
//   String code(allocator);
//   if (launcher.FindVisualStudioCode(code)) {
//       const StringView arguments[] = {"C:/Game", "-g", "C:/Game/Scripts/Main.sparks:12:1"};
//       (void)launcher.Launch(code.View(), arguments);
//   }
class SourceCodeLauncher {
public:
    virtual ~SourceCodeLauncher() = default;

    // 설치된 Visual Studio Code 실행 파일의 전체 경로를 executable에 담는다(UE
    // FVisualStudioCodeSourceCodeAccessor::RefreshAvailability). 오류: 설치되지 않음·등록된 파일이
    // 없음 NotFound, 찾는 방법이 없는 플랫폼 Unsupported, 담기 실패 OutOfMemory.
    virtual Result<void> FindVisualStudioCode(String& executable) noexcept = 0;

    // executable을 arguments로 부모 수명에 묶이지 않게 띄운다(platform::LaunchDetachedProcess).
    // 오류: 빈 실행 파일·인자가 너무 많음 InvalidArgument, 그 밖은 실행 함수의 원인(FileErrorCode).
    virtual Result<void> Launch(StringView executable,
                                Span<const StringView> arguments) noexcept = 0;

    // path를 OS가 그 형식에 연결한 앱으로 연다(platform::OpenFileWithDefaultApp — 줄로 옮기지
    // 않는다). 오류: 빈 경로·제어 문자 InvalidArgument, 없는 파일·연결된 앱 없음 NotFound, 폴더
    // InvalidArgument, 지원하지 않는 플랫폼 Unsupported, 그 밖 DependencyFailed.
    virtual Result<void> OpenWithDefaultApp(StringView path) noexcept = 0;
};

// 이 플랫폼의 진짜 실행기다. Windows는 레지스트리 HKCU, 없으면 HKLM의
// SOFTWARE\Classes\Applications\Code.exe\shell\open\command 기본 값에서 VS Code를 찾는다. 다른
// 플랫폼의 찾기는 아직 Unsupported다(Mac은 확인 단계, Linux는 플랫폼 층이 생길 때). 상태가 없어
// 아무 스레드에서나 만들 수 있다. allocator는 레지스트리 값을 읽는 임시 버퍼에 쓰고 이 객체보다
// 오래 살아야 한다.
class ROCKS_SOURCECODEACCESS_API PlatformSourceCodeLauncher final : public SourceCodeLauncher {
public:
    // Launch가 넘길 수 있는 인자 수의 상한이다(VS Code 줄 열기는 셋을 쓴다).
    static constexpr usize MaxArguments = 8;

    explicit PlatformSourceCodeLauncher(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    Result<void> FindVisualStudioCode(String& executable) noexcept override;
    Result<void> Launch(StringView executable, Span<const StringView> arguments) noexcept override;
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

} // namespace detail

} // namespace rocks::source_code
