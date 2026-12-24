#pragma once

#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageKey.h>

// 시간 눈금의 그림이다(Docs/Design/UiToolkit 53.12.8절 — Engine/Content/Ui/Icons/Time 아래 SVG).
namespace rocks::ui::icons {

// 재생 위치 손잡이다(UE Sequencer ScrubHandle). 흰색이고 쓰는 쪽이 색을 곱한다.
inline constexpr Vec2 PlayheadHandleSize{13.0f, 14.0f};
inline constexpr VectorImageKey PlayheadHandle = VectorImageKey::FromPath("Time/PlayheadHandle");

} // namespace rocks::ui::icons
