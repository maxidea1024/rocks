#include <Platform/LaunchUrl.h>

#include "../Common/LaunchUrlInput.h"
#include <Base/Compiler.h>

// macOS 구현은 Mac/ShellOpen.cpp다.
#if !ROCKS_PLATFORM_MAC

namespace rocks::platform {

// Android·iOS는 아직 URL을 열지 않는다(Docs/Design/UiToolkit 27.10절 — Android 단계 ACTION_VIEW
// Intent). 글자 검사는 Win64와 같다(UTF-8은 열 때 검사하므로 여기서는
// 보지 않는다 — 열지 않으니 Unsupported). 호출자(Core OpenUrl)가 경고 로그를 남긴다.
FileStatus LaunchUrl(const char* url, usize bytes, UrlLaunchReport& report) noexcept {
    report = {};
    if (!detail::IsLaunchableUrl(url, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    return {FileCode::Unsupported, 0};
}

} // namespace rocks::platform

#endif
