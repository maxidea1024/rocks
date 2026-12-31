#pragma once

#include <Base/Types.h>

namespace rocks::launcher {

// 설정 파일을 읽지 못한 까닭이다(Docs/Design/PackageLauncher.ko.md 2절).
enum class LaunchFileError : uint8 {
    None,
    // UTF-8이 아니거나 NUL이 들어 있다.
    BadText,
    // 줄이 LaunchFile::MaxLines보다 많다.
    TooManyLines,
    // 실행 파일을 적은 줄이 없다.
    NoExecutable,
    // 실행 파일 경로가 이 폴더 밖을 가리킬 수 있다(드라이브, 맨 앞의 구분자, `..`).
    BadExecutable,
    OutOfMemory
};

} // namespace rocks::launcher
