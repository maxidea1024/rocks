#pragma once

#include <World/Pointer/PointerHit.h>
#include <World/Pointer/PointerTarget.h>

namespace rocks {

class World;

// 포인터 이벤트를 Actor와 컴포넌트에 보낸다(Docs/Design/TouchInput.ko.md 5.5절). PlayerController가
// 부른다. 처리기가 대상을 파괴할 수 있으므로 부를 때마다 handle을 다시 풀고, 파괴 대기 중인 것에는
// 보내지 않는다. 게임 스레드 전용이다.

// pointer.hit이 맞힌 것에 누름(released가 거짓)이나 놓음을 보낸다: Actor hook → Actor 이벤트 →
// 컴포넌트 이벤트. 맞힌 컴포넌트가 없으면 아무 일도 없다(UE DispatchOnClicked·
// DispatchOnInputTouchBegin·End).
ROCKS_WORLD_API void DispatchPointerButton(World& world, const PointerHit& pointer,
                                           bool released) noexcept;

// previous에서 pointer.hit이 맞힌 것으로 옮겨 간 것을 알리고 새 대상을 돌려준다: 앞 컴포넌트 나감 →
// 앞 Actor 나감 → 새 Actor 들어옴 → 새 컴포넌트 들어옴. 같은 Actor 안에서 옮기면 Actor에는 보내지
// 않고, 같은 컴포넌트면 아무것도 보내지 않는다(UE DispatchTouchOverEvents·
// DispatchMouseOverEvents).
//
// 사용 예:
//   over = DispatchPointerOver(world, over, pointer);
ROCKS_WORLD_API PointerTarget DispatchPointerOver(World& world, const PointerTarget& previous,
                                                  const PointerHit& pointer) noexcept;

} // namespace rocks
