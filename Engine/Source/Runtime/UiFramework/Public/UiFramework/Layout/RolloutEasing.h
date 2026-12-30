#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 펼침 배율 애니메이션의 easing이다(UE ECurveEaseFunction 중 쓰는 것 — Linear·CubicIn·CubicOut).
enum class RolloutEasing : uint8 {
    Linear,
    // 천천히 시작해 빨라진다(UE CubicIn — 접힘).
    CubicIn,
    // 빠르게 시작해 느려진다(UE CubicOut — 펼침).
    CubicOut
};

} // namespace rocks::ui
