#pragma once

#include <Platform/File.h>

// URL을 OS 기본 처리기로 연다(UE FPlatformProcess::LaunchURL — Docs/Design/UiToolkit 27.10절).
// 허용 스킴 같은 정책은 거르지 않는다. 앱 코드는 이 함수를 직접 부르지 않고 Core OpenUrl(정책 판정
// → 이 함수 → 원인 로그)을 쓴다. 이 층은 로그를 남기지 못하므로 어느 경로로 열었는지와 대체 원인을
// report에 돌려준다(조용한 대체를 만들지 않는다 — 호출자가 로그로 남긴다).
//
// - Win64: http·https는 기본 브라우저 명령(AssocQueryStringW "http" open)을 실행 파일과 인자로 나눠
//   %1을 URL로 바꿔(없으면 끝에 "URL") CreateProcessW로 직접 실행한다(UE LaunchWebURL —
//   ShellExecute를 피한다). 명령을 얻지 못하거나 모양이 다르거나 실행이 실패하면 ShellExecuteExW로
//   연다(UE 마지막 대체 경로). 그 밖의 스킴은 ShellExecuteExW("open")다. 셸 호출은 COM STA
//   스레드에서 부르는 것이 좋고, 동기 호출이라 짧게 막힐 수 있다.
// - macOS: LaunchServices(LSOpenCFURLRef)가 기본 앱으로 연다. route는 http·https도 Shell이다.
// - Android·iOS: Unsupported(Android 단계 ACTION_VIEW).
//
// 실패: 빈 URL과 제어 문자·공백·큰따옴표·백슬래시가 든 URL(명령줄 인용이 깨지거나 인자가 나뉜다)은
// InvalidArgument, 잘못된 UTF-8은 InvalidArgument(Win64 — ERROR_NO_UNICODE_TRANSLATION), 연결된 앱
// 없음은 NotFound, 그 밖의 셸 실패는 SystemError다(nativeError에 GetLastError, macOS는
// OSStatus).
//
// 사용 예(Core OpenUrl):
//   platform::UrlLaunchReport report;
//   const platform::FileStatus status = platform::LaunchUrl(url.Data(), url.ByteCount(), report);
//   if (report.route == platform::UrlLaunchReport::Route::ShellAfterBrowserFailure) { ... 경고 ...
//   }
namespace rocks::platform {

// LaunchUrl이 실제로 연 경로와 대체 원인이다.
struct UrlLaunchReport {
    enum class Route : uint8 {
        // 열지 않았다(인자 오류·미지원).
        None,
        // 기본 브라우저 명령을 직접 실행했다.
        DefaultBrowser,
        // 셸로 열었다(http·https가 아닌 스킴, macOS는 모든 스킴).
        Shell,
        // 브라우저 직접 실행이 안 돼 셸로 넘어갔다(browserStep·browserError가 원인).
        ShellAfterBrowserFailure
    };

    // 브라우저 직접 실행이 멈춘 단계다.
    enum class BrowserStep : uint8 {
        None,
        // 기본 브라우저 명령을 얻지 못했다(browserError는 HRESULT).
        QueryCommand,
        // 명령에 따옴표로 감싼 실행 파일이 없다.
        CommandShape,
        // 명령줄을 만들지 못했다(UTF-16 변환·메모리).
        BuildCommandLine,
        // CreateProcessW가 실패했다(browserError는 GetLastError).
        StartProcess
    };

    Route route = Route::None;
    BrowserStep browserStep = BrowserStep::None;
    uint32 browserError = 0;
};

ROCKS_PLATFORMBASE_API FileStatus LaunchUrl(const char* url, usize bytes,
                                            UrlLaunchReport& report) noexcept;

} // namespace rocks::platform
