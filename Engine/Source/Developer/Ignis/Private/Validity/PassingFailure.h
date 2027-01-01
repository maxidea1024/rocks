#pragma once

#include <Core/Error.h>

namespace rocks::bake_validity {

// 에셋을 읽지 못한 까닭이 잠깐의 것인지다. 참이면 에셋이 그대로여도 다시 읽는다.
constexpr bool IsPassingFailure(ErrorCode error) noexcept {
    // 다른 프로그램이 파일을 쥐고 있으면 Busy나 DependencyFailed(FileErrorCode)로 온다.
    // StaleHandle은 색인이 아직 새 파일을 모른다는 뜻이다.
    switch (error) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::Busy:
    case ErrorCode::DependencyFailed:
    case ErrorCode::IoError:
    case ErrorCode::StaleHandle:
        return true;
    default:
        return false;
    }
}

} // namespace rocks::bake_validity
