#include "../Common/DirectoryWatchInternal.h"

// iOS에는 디렉터리 감시 backend가 없다(FSEvents는 macOS 전용이다 — Docs/Design/IosPlatform.ko.md
// 4절). 앱 컨테이너 밖 파일을 다른 프로세스가 고칠 일이 없으므로 감시는 Unsupported다.
namespace rocks::platform::detail {

struct WatchBackend {};

FileStatus WatchOpen(const char*, usize, WatchBackend*& backend) noexcept {
    backend = nullptr;
    return {FileCode::Unsupported, 0};
}

FileStatus WatchCollect(WatchBackend&, WatchEventQueue&) noexcept {
    return {FileCode::Unsupported, 0};
}

bool WatchWait(WatchBackend&, uint32) noexcept {
    return false;
}

void WatchClose(WatchBackend*) noexcept {
}

} // namespace rocks::platform::detail
