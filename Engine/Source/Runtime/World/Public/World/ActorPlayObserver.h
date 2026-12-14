#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Actor 놀이 시작·끝 알림 종류다(Docs/Design/AiRuntime 9.5절 — UE APawn::OnPawnBeginPlay·
// AActor::OnEndPlay delegate의 자리).
enum class ActorPlayChange : uint8 {
    // Actor가 Playing이 된 직후다(OnStart·초기 겹침 뒤).
    Started,
    // Started를 받은 Actor가 정리되기 직전이다(OnFrameworkEndPlay 앞).
    Ending,
};

// World Actor 관찰자 함수다(World::SetActorPlayObserver — context는 등록할 때 넘긴 값). 관찰자는
// actor를 읽을 수 있고 World 구조를 바꾸지 않는다(Spawn·Destroy 금지 — 계약).
using ActorPlayObserver = void (*)(void* context, ObjectHandle actor,
                                   ActorPlayChange change) noexcept;

} // namespace rocks
