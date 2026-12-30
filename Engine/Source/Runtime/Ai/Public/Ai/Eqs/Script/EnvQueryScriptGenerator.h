#pragma once

#include <Ai/Eqs/Script/EnvQueryScriptObject.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 EQS 생성기를 만드는 기반이다(UE UEnvQueryGenerator_BlueprintBase — Docs/Design/AiRuntime
// 14.15절). 에셋 노드 EnvQueryGeneratorScript가 파생 클래스를 고른다. 객체는 EnvQueryManager가
// template의 생성기마다 하나를 만들어 질의들이 나눠 쓴다. 그래서 필드가 질의 사이에 이어진다.
//
// 사용 예(Sparks — context 위치마다 위쪽 점 하나):
//   class Above : EnvQueryScriptGenerator {
//       @edit var Height: float = 200.0;
//       override fn DoItemGeneration() {
//           for (at in ContextLocations()) {
//               AddGeneratedVector(at + vec3(0.0, 0.0, Height));
//           }
//       }
//   }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_AI_API EnvQueryScriptGenerator : public EnvQueryScriptObject {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryScriptGenerator(Allocator& allocator) noexcept;

    // item을 만든다(UE DoItemGeneration·DoItemGenerationFromActors). 안에서 AddGenerated…를 부른다.
    // C++ 본문은 비어 있다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void DoItemGeneration() noexcept;

    // --- 스크립트가 부르는 함수 ---
    //
    // 모두 DoItemGeneration 안에서만 쓴다. 밖이면 Warning 뒤 비었거나 무시한다.

    // 노드 context의 위치들이다(cm). 부를 때 준비한다. 값이 없으면 비었다.
    ROCKS_FUNCTION(ScriptCallable) Array<Vec3d> ContextLocations() noexcept;

    // 노드 context의 Actor들이다(null은 뺀다). Actor를 주지 않는 context면 비었다.
    ROCKS_FUNCTION(ScriptCallable) Array<WeakObjectRef<Actor>> ContextActors() noexcept;

    // 위치 item(cm)을 더한다(UE AddGeneratedVector). 노드의 item 형식이 Actor면 Error 뒤 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void AddGeneratedVector(Vec3d location) noexcept;

    // Actor item을 더한다(UE AddGeneratedActor). 노드의 item 형식이 Point면 Error 뒤 Actor의 위치를
    // 더한다.
    ROCKS_FUNCTION(ScriptCallable) void AddGeneratedActor(WeakObjectRef<Actor> actor) noexcept;

private:
    // 부르는 중인 질의다(아니면 Warning 뒤 null).
    EnvQueryInstance* ActiveQuery(uint32 bit, StringView function) noexcept;
};

} // namespace rocks
