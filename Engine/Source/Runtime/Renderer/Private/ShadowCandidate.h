#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 화면 반지름으로 고르는 그림자 후보(local 광원 행 또는 물체 행)다.
struct ShadowCandidate {
    uint32 row = 0;
    double screenRadius = 0.0;
};

// left를 먼저 고르는가다(화면 반지름 큰 것부터, 같으면 행 순).
inline bool IsLargerShadowCandidate(const ShadowCandidate& left,
                                    const ShadowCandidate& right) noexcept {
    return left.screenRadius != right.screenRadius ? left.screenRadius > right.screenRadius
                                                   : left.row < right.row;
}

} // namespace rocks::render
