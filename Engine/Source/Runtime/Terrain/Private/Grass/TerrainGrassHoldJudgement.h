#pragma once

#include <Core/Error.h>

namespace rocks {

// 쥔 자리 하나를 보는 동안 모은 답이다.
struct TerrainGrassHoldJudgement {
    // 더 기다리면 나아질 것이 있다.
    bool isWaiting = false;
    // 처음 찾은 오류다.
    ErrorCode error = ErrorCode::None;

    void Note(ErrorCode found) noexcept {
        if (error == ErrorCode::None) {
            error = found;
        }
    }
};

} // namespace rocks
