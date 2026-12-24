#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 채널을 어떻게 나눠 고치는지다.
enum class DistributionLayout : uint8 {
    // 값 하나를 모든 채널이 함께 쓴다. 채널이 하나인 값도 이것이다.
    Uniform,
    // 채널마다 따로 고친다.
    PerChannel,
    // 채널 셋이나 넷을 색 하나(R·G·B·A)로 고친다.
    Color,
};

} // namespace rocks::ui
