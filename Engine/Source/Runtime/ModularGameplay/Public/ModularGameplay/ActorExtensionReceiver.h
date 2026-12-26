#pragma once

#include <Core/Result.h>

namespace rocks {

class Actor;

// Actor가 게임 기능의 컴포넌트와 event를 받겠다고 알리는 도우미다(UE
// AddGameFrameworkComponentReceiver — Docs/Design/ModularGameplay 3.2절). 게임 World가
// 아니거나(편집·미리보기, GameInstance 없이 만든 World) ActorExtensionSubsystem이 없는 게임이면
// 아무것도 하지 않고 성공한다. 오류는 ActorExtensionSubsystem::AddReceiver·RemoveReceiver와 같다.
//
// 사용 예:
//   Result<void> HeroPawn::OnAwake() noexcept {
//       return AddExtensionReceiver(*this);
//   }
//
//   void HeroPawn::OnDestroy(EndPlayReason) noexcept {
//       (void)RemoveExtensionReceiver(*this);
//   }
ROCKS_MODULARGAMEPLAY_API Result<void> AddExtensionReceiver(Actor& actor) noexcept;
ROCKS_MODULARGAMEPLAY_API Result<void> RemoveExtensionReceiver(Actor& actor) noexcept;

} // namespace rocks
