#pragma once

#include <Ai/Eqs/Script/EnvQueryScriptCallState.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// EQS 스크립트 context와 생성기의 공통 기반이다(Docs/Design/AiRuntime 14.15절). 객체는
// EnvQueryManager가 World에 만들고 끝낸다. 저장·복제하지 않는다.
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_AI_API EnvQueryScriptObject : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryScriptObject(Allocator& allocator) noexcept;

    // 질의 주인이다(UE GetQuerier). 질의가 이 객체를 부르는 동안에만 값이 있다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<Object> Querier() const noexcept;

    // 질의 주인이 Actor면 그것이다. 부르는 동안에만 값이 있다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<Actor> QuerierActor() const noexcept;

    // 호출 상태다(실행 객체가 채운다).
    EnvQueryScriptCallState& CallState() noexcept {
        return state_;
    }

protected:
    // 결과 배열을 만드는 allocator다.
    Allocator& ResultAllocator() const noexcept {
        return *allocator_;
    }

    // function을 부를 때가 아니면 객체·함수마다 한 번 Warning이다.
    void WarnOutsideCall(uint32 bit, StringView function) noexcept;

    ROCKS_NATIVE() EnvQueryScriptCallState state_;

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks
