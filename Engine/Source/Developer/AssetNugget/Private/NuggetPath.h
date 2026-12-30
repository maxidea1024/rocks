#pragma once

#include <Core/Text/Path.h>
#include <Core/Text/StringView.h>

// 캐시 폴더로 쓸 수 있는 경로인지 본다(Docs/Design/AssetSystem 9.1절 결정 4, 9.2.2절).
namespace rocks::nugget_detail {

// 상대, POSIX 루트, Windows 드라이브 절대, UNC 경로다. 프로세스의 현재 드라이브나 폴더에 따라
// 자리가 바뀌는 Windows 경로(`\x`, `C:x`)와 device namespace는 아니다.
inline bool IsUsableNuggetPath(StringView path) noexcept {
    auto root = Path::Root(path);
    return root && root.Value() != PathRoot::WindowsCurrentDriveRoot &&
           root.Value() != PathRoot::WindowsDriveRelative;
}

inline bool IsAbsoluteNuggetPath(StringView path) noexcept {
    return IsUsableNuggetPath(path) && Path::Root(path).Value() != PathRoot::Relative;
}

} // namespace rocks::nugget_detail
