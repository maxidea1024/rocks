#include "../Common/LaunchUrlInput.h"
#include "../Posix/PosixFileError.h"

#include <Platform/LaunchUrl.h>
#include <Platform/Memory.h>
#include <Platform/OpenFileWithDefaultApp.h>
#include <Platform/RevealInFileManager.h>

#include <CoreServices/CoreServices.h>
#include <crt_externs.h>
#include <limits.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>

// macOS의 URL·파일·Finder 열기다. LaunchServices(LSOpenCFURLRef)를 쓴다. 이 층은 AppKit을 링크하지
// 않으므로 Finder에서 파일을 고르는 것은 /usr/bin/open -R이 한다(NSWorkspace와 같은 결과다).
namespace rocks::platform {

namespace {

// CoreFoundation 객체 하나를 쥔다.
class OwnedUrl final {
public:
    explicit OwnedUrl(CFURLRef url) noexcept : url_(url) {
    }

    ~OwnedUrl() {
        if (url_ != nullptr) {
            CFRelease(url_);
        }
    }

    OwnedUrl(const OwnedUrl&) = delete;
    OwnedUrl& operator=(const OwnedUrl&) = delete;

    CFURLRef Get() const noexcept {
        return url_;
    }

private:
    CFURLRef url_ = nullptr;
};

FileStatus ShellOpen(CFURLRef url) noexcept {
    const OSStatus status = LSOpenCFURLRef(url, nullptr);
    if (status == noErr) {
        return {};
    }

    const bool missing = status == kLSApplicationNotFoundErr || status == fnfErr;
    return {missing ? FileCode::NotFound : FileCode::SystemError, static_cast<uint32>(status)};
}

// path를 NUL로 끝난 out에 옮기고 정보를 읽는다. 없는 경로는 NotFound다.
FileStatus StatPath(const char* path, usize bytes, char (&out)[PATH_MAX],
                    struct stat& info) noexcept {
    if (bytes >= sizeof(out)) {
        return {FileCode::InvalidArgument, 0};
    }

    MemoryCopy(out, path, bytes);
    out[bytes] = '\0';
    return stat(out, &info) == 0 ? FileStatus{} : detail::PosixFileError(errno);
}

// 상대 경로는 현재 작업 폴더에 붙는다.
CFURLRef UrlOfPath(const char* path, usize bytes, bool directory) noexcept {
    return CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8*>(path), static_cast<CFIndex>(bytes),
        directory ? static_cast<Boolean>(1) : static_cast<Boolean>(0));
}

} // namespace

FileStatus LaunchUrl(const char* url, usize bytes, UrlLaunchReport& report) noexcept {
    report = {};
    if (!detail::IsLaunchableUrl(url, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    const OwnedUrl native(CFURLCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(url),
                                               static_cast<CFIndex>(bytes), kCFStringEncodingUTF8,
                                               nullptr));
    if (native.Get() == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }

    const FileStatus opened = ShellOpen(native.Get());
    if (opened) {
        report.route = UrlLaunchReport::Route::Shell;
    }

    return opened;
}

FileStatus OpenFileWithDefaultApp(const char* path, usize bytes) noexcept {
    if (!detail::IsDefaultAppPath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    char native[PATH_MAX];
    struct stat info{};
    if (const FileStatus found = StatPath(path, bytes, native, info); !found) {
        return found;
    }

    if (S_ISDIR(info.st_mode)) {
        return {FileCode::WrongType, 0};
    }

    const OwnedUrl url(UrlOfPath(path, bytes, false));
    return url.Get() != nullptr ? ShellOpen(url.Get()) : FileStatus{FileCode::InvalidArgument, 0};
}

FileStatus RevealInFileManager(const char* path, usize bytes) noexcept {
    if (!detail::IsRevealablePath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    char native[PATH_MAX];
    struct stat info{};
    if (const FileStatus found = StatPath(path, bytes, native, info); !found) {
        return found;
    }

    const bool directory = S_ISDIR(info.st_mode);
    const OwnedUrl url(UrlOfPath(path, bytes, directory));
    if (url.Get() == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }

    if (directory) {
        return ShellOpen(url.Get());
    }

    // 절대 경로로 넘긴다('-'로 시작하는 상대 경로가 옵션으로 읽히지 않는다).
    if (!CFURLGetFileSystemRepresentation(url.Get(), static_cast<Boolean>(1),
                                          reinterpret_cast<UInt8*>(native),
                                          static_cast<CFIndex>(sizeof(native)))) {
        return {FileCode::InvalidArgument, 0};
    }

    char executable[] = "/usr/bin/open";
    char reveal[] = "-R";
    char* const arguments[] = {executable, reveal, native, nullptr};
    pid_t child = 0;
    const int spawned =
        posix_spawn(&child, executable, nullptr, nullptr, arguments, *_NSGetEnviron());
    if (spawned != 0) {
        return detail::PosixFileError(spawned);
    }

    int result = 0;
    pid_t waited = 0;
    do {
        waited = waitpid(child, &result, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0) {
        return detail::PosixFileError(errno);
    }

    const bool succeeded = WIFEXITED(result) && WEXITSTATUS(result) == 0;
    return succeeded ? FileStatus{}
                     : FileStatus{FileCode::SystemError, static_cast<uint32>(result)};
}

} // namespace rocks::platform
