#include <Platform/LaunchUrl.h>

namespace rocks::platform {

// Android·Mac은 아직 URL을 열지 않는다(Docs/Design/UiToolkit 27.10절 — Android 단계 ACTION_VIEW
// Intent, Mac 확인 단계 NSWorkspace). 입력 검사는 Win64와 같다. 호출자(Core OpenUrl)가 경고 로그를
// 남긴다.
FileStatus LaunchUrl(const char* url, usize bytes, UrlLaunchReport& report) noexcept {
    report = {};
    if (!url || bytes == 0) {
        return {FileCode::InvalidArgument, 0};
    }

    for (usize i = 0; i < bytes; ++i) {
        if (url[i] == '\0' || url[i] == '"') {
            return {FileCode::InvalidArgument, 0};
        }
    }

    return {FileCode::Unsupported, 0};
}

} // namespace rocks::platform
