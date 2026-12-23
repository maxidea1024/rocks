#pragma once

#include <Ai/Eqs/Script/EnvQueryScriptObject.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 EQS context를 만드는 기반이다(UE UEnvQueryContext_BlueprintBase — Docs/Design/AiRuntime
// 14.15절). 노드의 context 필드에 파생 클래스의 TypeId를 넣으면 질의가 그 값을 쓴다. 객체는
// EnvQueryManager마다 클래스 하나에 하나다(질의들이 나눠 쓴다).
//
// Provide… 넷 가운데 하나를 재정의한다. 여럿이면 아래에 선언한 것이 이긴다(UE 순서). 질의 주인이
// 없으면 부르지 않는다. C++ 본문은 비어 있다.
//
// 사용 예(Sparks — 아군 위치들):
//   class Allies : EnvQueryScriptContext {
//       override fn ProvideActorsSet(querier: Actor?) {
//           for (ally in FindAllies(querier)) { AddActor(ally); }
//       }
//   }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_AI_API EnvQueryScriptContext : public EnvQueryScriptObject {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryScriptContext(Allocator& allocator) noexcept;

    // --- 재정의 가능(UE BlueprintImplementableEvent) ---

    // Actor 하나다. 비었으면 값이 없다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual WeakObjectRef<Actor> ProvideSingleActor(WeakObjectRef<Actor> querier) noexcept;

    // 위치 하나다(cm). NotFound면 값이 없다. 다른 오류는 Error 로그 뒤 값이 없다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<Vec3d> ProvideSingleLocation(WeakObjectRef<Actor> querier) noexcept;

    // Actor 여럿이다. 안에서 AddActor를 부른다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ProvideActorsSet(WeakObjectRef<Actor> querier) noexcept;

    // 위치 여럿이다. 안에서 AddLocation을 부른다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ProvideLocationsSet(WeakObjectRef<Actor> querier) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // context 값에 Actor를 더한다. 빈 것은 버린다. ProvideActorsSet 밖이면 Warning 뒤 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void AddActor(WeakObjectRef<Actor> actor) noexcept;

    // context 값에 위치(cm)를 더한다. 무효 위치는 버린다. ProvideLocationsSet 밖이면 Warning 뒤
    // 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void AddLocation(Vec3d location) noexcept;
};

} // namespace rocks
