#include <Platform/OpenFileWithDefaultApp.h>

namespace rocks::platform {

// Android·Mac은 아직 기본 앱으로 열지 않는다(Mac 확인 단계 NSWorkspace openURL — LaunchUrl과
// 같다). 글자 검사는 Win64와 같다. 호출자가 경고 로그를 남긴다.
FileStatus OpenFileWithDefaultApp(const char* path, usize bytes) noexcept {
    if (!detail::IsDefaultAppPath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    return {FileCode::Unsupported, 0};
}

} // namespace rocks::platform
