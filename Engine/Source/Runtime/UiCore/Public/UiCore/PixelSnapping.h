#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 그린 꼭짓점을 창(또는 보관 표면) 픽셀에 맞추는지다(Docs/Design/UiToolkit 52.2절 1 — UE
// EWidgetPixelSnapping). Element마다 두고 그리는 동안 자손이 물려받는다. 창 뿌리는 SnapToPixel이다.
//   - Inherit: 부모 값을 따른다(기본).
//   - Disabled: 맞추지 않는다. 애니메이션으로 움직이는 표시·곡선처럼 소수 위치가 매끄러워야 하는
//     그림에 쓴다.
//   - SnapToPixel: 렌더 변환 뒤 꼭짓점 x·y를 가장 가까운 정수로 맞춘다(.5는 올림).
enum class PixelSnapping : uint8 {
    Inherit,
    Disabled,
    SnapToPixel
};

} // namespace rocks::ui
