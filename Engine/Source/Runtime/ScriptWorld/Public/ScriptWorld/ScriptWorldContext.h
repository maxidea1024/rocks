#pragma once

#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <ScriptWorld/WorldService.h>

namespace rocks {

// Sparks 문맥 이름 `World`가 가리키는 객체다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.1절
// f1-D3·D4). ScriptWorldSubsystem이 묶은 World마다 하나 만들어 runtime 문맥으로 두고, World
// 이벤트를 발행한다(Sparks `on World.GameStarted()` — World 이벤트 proxy). 게임 코드는 만들지
// 않는다(subsystem `Context()`로 찾는다).
//
// 사용 예(Sparks):
//   class Greeter : Actor {
//       on World.GameStarted() { ... }   // BeginPlay 뒤 첫 스크립트 단계에 한 번
//   }
//
// WorldOnly가 아니다: Actor·Level 장부 밖 transient 객체로 World registry에 직접 만들고(생성 허가
// 키 없음), subsystem이 RootRef로 수명을 쥔다. 저장·복제되지 않는다. 그 World의 WorldService
// instance는 `services`가 쥔다(19.3절 f2-D3).
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType)
class ROCKS_SCRIPTWORLD_API ScriptWorldContext : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptWorldContext(Allocator& allocator) noexcept
        : gameStarted(allocator), services(allocator) {
    }

    // World BeginPlay(Actor OnStart 앞)에 한 번 발행한다. 실행 밖 발행이라 Sparks handler는 다음
    // 스크립트 단계(ScriptInput)에 받는다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> gameStarted;

    // 이 World의 WorldService instance다(manifest `services` 순 — ScriptWorldSubsystem이 만들고
    // 끝낼 때 비운다, 19.5절 f2b-D3·D7). 게임 코드는 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly) ObjectRefArray<WorldService> services;
};

} // namespace rocks
