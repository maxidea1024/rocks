#pragma once

#include <Platform/File.h>

// 파일이나 폴더를 OS 파일 관리자에서 보인다(UE FPlatformProcess::ExploreFolder — Docs/Design/
// RocksStrata 31장 세부 14 c2, 설정 화면 Show in Explorer). 이 층은 로그를 남기지 못하므로 호출자가
// 실패를 로그로 남긴다.
//
// - Win64: 폴더면 셸 "explore"로 연다. 파일이면 `explorer.exe /select,"<경로>"`로 그 파일을 고른
//   창을 연다('/'는 '\'로 바꾼다 — UE와 같다). 셸 호출은 동기라 짧게 막힐 수 있다.
// - macOS: 폴더면 Finder로 연다. 파일이면 `/usr/bin/open -R`로 그 파일을 고른 Finder 창을 열고
//   명령이 끝날 때까지 기다린다.
// - Android·iOS: Unsupported.
//
// 실패: 빈 경로와 제어 문자·큰따옴표가 든 경로(명령줄 인용이 깨진다)는 InvalidArgument, 잘못된
// UTF-8은 InvalidArgument(Win64), 없는 경로는 NotFound, 그 밖의 셸 실패는 SystemError다
// (nativeError에 GetLastError, macOS는 OSStatus·errno·명령의 종료 상태).
//
// 사용 예:
//   const platform::FileStatus status =
//       platform::RevealInFileManager(path.Data(), path.ByteCount());
//   if (!status) { Log::Warning(...); }
namespace rocks::platform {

ROCKS_PLATFORMBASE_API FileStatus RevealInFileManager(const char* path, usize bytes) noexcept;

namespace detail {

// 드러낼 수 있는 경로 글자인지다(비지 않음, 제어 문자·큰따옴표 없음 — 모든 플랫폼이 같다).
inline bool IsRevealablePath(const char* path, usize bytes) noexcept {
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
