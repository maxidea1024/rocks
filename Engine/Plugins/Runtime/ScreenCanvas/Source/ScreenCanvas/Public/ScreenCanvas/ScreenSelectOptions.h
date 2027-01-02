#pragma once

#include <Meta/TypeSchema.h>

namespace rocks {

// ScreenCanvas::SelectActorsInRectangle가 고르는 조건이다.
//
// 사용 예(사각형에 완전히 든 Pawn만):
//   (void)canvas.SelectActorsInRectangle(from, to, actors,
//                                        {.type = ObjectTypeIdOf<Pawn>(), .fullyEnclosed = true});
struct ScreenSelectOptions {
    // 이 타입이거나 파생인 Actor만 고른다. 비우면 모든 Actor다.
    TypeId type{};
    // Actor의 상자가 사각형에 완전히 들어야 한다. 거짓이면 조금만 걸쳐도 고른다.
    bool fullyEnclosed = false;
    // 충돌을 켠 Component만으로 상자를 잰다.
    bool collidingOnly = false;
};

} // namespace rocks
