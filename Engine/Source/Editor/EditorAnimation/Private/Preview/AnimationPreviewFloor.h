#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::editor {

// 걷는 캐릭터를 미리 보기의 바닥 안에 둔다(Docs/Design/AnimationGraph 23.5절). 바닥은 원점에 중심을
// 둔 반지름 radius(cm)의 원판이다. at이 밖이면 반대쪽 가장자리로 옮긴 자리를, 안이면 at을 준다.
// 가장자리를 넘은 거리만큼 안으로 더 들어가므로 걸음이 이어진다. radius가 0 이하면 at 그대로다.
//
// 사용 예:
//   WrapOntoPreviewFloor(Vec2d(1010.0, 0.0), 1000.0);   // (-990, 0)
Vec2d WrapOntoPreviewFloor(Vec2d at, double radius) noexcept;

} // namespace rocks::editor
