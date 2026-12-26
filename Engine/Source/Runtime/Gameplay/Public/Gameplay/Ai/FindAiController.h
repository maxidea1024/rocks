#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// actor를 움직이는 AI Controller다(UE UAIBlueprintHelperLibrary::GetAIController). actor가 AI
// Controller면 그 자신, Pawn이면 그것을 조종하는 AI Controller다. 없거나 플레이어가 조종하면 빈
// handle이다.
//
// 사용 예:
//   const ObjectHandle controller = FindAiController(world, pawn);
//   if (controller.IsNull()) { return; }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_GAMEPLAY_API ObjectHandle FindAiController(World& world, ObjectHandle actor) noexcept;

} // namespace rocks
