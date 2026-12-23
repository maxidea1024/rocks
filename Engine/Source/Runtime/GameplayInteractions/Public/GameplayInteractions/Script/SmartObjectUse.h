#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <GameplayInteractions/InteractionAbortReason.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

class AiTaskUseSmartObject;

// Sparks가 시작한 자리 쓰기 하나다(UE UAITask_UseGameplayInteraction의 비동기 노드 —
// Docs/Design/SmartObject 7.2절). SmartObjectSystem이 만들고 끝을 알린 다음 프레임까지 붙잡는다.
// 스크립트의 참조는 붙잡지 않으므로 그 뒤에는 null일 수 있다. 결과는 Finished를 기다린 직후에
// 읽는다. 스크립트가 놓아도 쓰기는 이어진다. 게임 코드는 만들지 않는다.
//
// 사용 예(Sparks):
//   let use = objects.Use(controller, claim) ?? return;
//   await use.Finished;
ROCKS_CLASS(ScriptType)
class ROCKS_GAMEPLAYINTERACTIONS_API SmartObjectUse final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectUse(Allocator& allocator) noexcept;
    ~SmartObjectUse() noexcept;

    // 쓰기가 끝나고 자리를 비웠다. 다음 SmartObjectSystem 프레임에 한 번 온다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> finished;

    // finished를 보냈는지다. 자리는 그보다 먼저 비었을 수 있다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsFinished() const noexcept {
        return finished_;
    }

    // tree가 성공으로 끝났고 중단이 없었다. 끝나기 전에는 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool Succeeded() const noexcept {
        return succeeded_;
    }

    // 중단한 까닭이다. 중단이 없었으면 None이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) InteractionAbortReason AbortReason() const noexcept {
        return abortReason_;
    }

    // 쓰기를 멈춘다. 이미 끝났으면 아무 일도 없다.
    ROCKS_FUNCTION(ScriptCallable) void Abort() const noexcept;

private:
    friend class SmartObjectSystem;

    // SmartObjectSystem이 둔다. 끝을 알린 뒤 비운다.
    ROCKS_NATIVE() SharedPtr<AiTaskUseSmartObject> task_;
    ROCKS_NATIVE() InteractionAbortReason abortReason_ = InteractionAbortReason::None;
    ROCKS_NATIVE() bool finished_ = false;
    ROCKS_NATIVE() bool succeeded_ = false;
};

} // namespace rocks
