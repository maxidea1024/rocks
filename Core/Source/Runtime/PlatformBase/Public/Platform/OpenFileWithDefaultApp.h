#pragma once

#include <Platform/File.h>

// 파일을 OS에 연결된 기본 앱으로 연다(UE FPlatformProcess::LaunchFileInDefaultExternalApplication —
// Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D3, 편집기 설정 Source Code Editor의 System
// Default). 줄로 옮기지 않는다. 이 층은 로그를 남기지 못하므로 호출자가 실패를 로그로 남긴다.
//
// - Win64: 셸 "open"(ShellExecuteExW — 연결된 앱이 파일을 연다, '/'는 '\'로 바꾼다). 셸 호출은
//   동기라 짧게 막힐 수 있다. COM STA 스레드(UI 스레드)에서 부르는 것이 좋다.
// - macOS: LaunchServices(LSOpenCFURLRef)다.
// - Android·iOS: Unsupported.
//
// 실패: 빈 경로와 제어 문자·큰따옴표가 든 경로는 InvalidArgument, 잘못된 UTF-8은
// InvalidArgument(Win64), 없는 파일은 NotFound, 폴더는 WrongType(Win64·macOS), 연결된 앱이 없으면
// NotFound(Win64 ERROR_NO_ASSOCIATION — nativeError로 가른다), 그 밖의 셸 실패는
// SystemError다(nativeError에 GetLastError, macOS는 OSStatus·errno).
//
// 사용 예:
//   const platform::FileStatus status =
//       platform::OpenFileWithDefaultApp(path.Data(), path.ByteCount());
//   if (!status) { Log::Warning(...); }
namespace rocks::platform {

ROCKS_PLATFORMBASE_API FileStatus OpenFileWithDefaultApp(const char* path, usize bytes) noexcept;

namespace detail {

// 기본 앱으로 열 수 있는 경로 글자인지다(비지 않음, 제어 문자·큰따옴표 없음 — 모든 플랫폼이 같다).
inline bool IsDefaultAppPath(const char* path, usize bytes) noexcept {
    if (path == nullptr || bytes == 0) {
        return false;
    }

    for (usize index = 0; index < bytes; ++index) {
        const auto unit = static_cast<unsigned char>(path[index]);
        if (unit < 0x20 || unit == 0x7F || unit == '"') {
            return false;
        }
    }

    return true;
}

} // namespace detail

} // namespace rocks::platform
