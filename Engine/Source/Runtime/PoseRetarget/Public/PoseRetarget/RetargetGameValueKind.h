#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임이 매 프레임 주는 값의 종류다(Docs/Design/PoseRetarget 5.2절).
ROCKS_ENUM()
enum class RetargetGameValueKind : uint8 {
    // 숫자 칸이나 벡터의 성분에 쓴다.
    Number,
    Bool,
    // 벡터 칸 전체에 쓴다.
    Vector,
    // 회전 칸 전체에 쓴다.
    Rotation,
};

inline constexpr uint32 RetargetGameValueKindCount = 4;

} // namespace rocks
