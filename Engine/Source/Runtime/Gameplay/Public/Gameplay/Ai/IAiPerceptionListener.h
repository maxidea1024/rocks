#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// perception 자극을 받는 쪽이다(UE IAIPerceptionListenerInterface — Docs/Design/AiRuntime 9.6절).
// AiController가 구현한다. damage·touch·prediction 감각이 사건 대상(Actor 또는 Pawn의
// Controller)에서 이 interface로 perception component를 찾는다. Gameplay는 perception component
// 형식을 모르므로 handle을 돌려준다.
//
// 사용 예:
//   if (const auto* listener = ObjectCast<IAiPerceptionListener>(object)) {
//       const ObjectHandle perception = listener->PerceptionComponent();
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_GAMEPLAY_API IAiPerceptionListener {
    ROCKS_GENERATED_BODY()

public:
    // perception component다(UE GetPerceptionComponent — 기본 null).
    virtual ObjectHandle PerceptionComponent() const noexcept {
        return ObjectHandle();
    }

protected:
    ~IAiPerceptionListener() = default;
};

} // namespace rocks
