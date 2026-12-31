#pragma once

#include <AssetNugget/SharedShaderNuggets.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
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

// 환경 변수에서 읽은 값으로 공유 폴더를 정한다(ApplySharedShaderNuggetVariable의 뒤쪽 — 시험이 변수
// 없이 부른다). readError는 변수를 읽은 결과다. problem과 오류는 그 함수와 같다.
inline Result<void> ApplySharedShaderNuggetText(ErrorCode readError, StringView text,
                                                String& problem) noexcept {
    problem.Clear();
    if (readError == ErrorCode::NotFound || (readError == ErrorCode::None && text.IsEmpty())) {
        return Result<void>::Success();
    }

    const bool isRead = readError == ErrorCode::None;
    auto applied = isRead ? SetSharedShaderNuggetPath(text) : Result<void>::Failure(readError);
    if (applied) {
        return applied;
    }

    StringBuilder<512> line(problem.GetAllocator());
    const StringView variable(SharedShaderNuggetVariable);
    const StringView code = ErrorCodeName(applied.Error());
    auto written = isRead ? line.TryAppendFormat("{}: '{}' must be an absolute folder path ({})",
                                                 variable, text, code)
                          : line.TryAppendFormat("{}: the value could not be read, it can be at "
                                                 "most {} bytes long ({})",
                                                 variable, SharedShaderNuggetPathMaxBytes, code);
    if (written) {
        written = problem.TryAssign(line.View());
    }

    return Result<void>::Failure(written ? applied.Error() : written.Error());
}

} // namespace rocks::nugget_detail
