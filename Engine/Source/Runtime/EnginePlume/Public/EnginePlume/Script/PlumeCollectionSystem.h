#pragma once

#include <EnginePlume/PlumeCollectionValues.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

// Sparks가 World의 매개변수 컬렉션 값을 얻는 World 객체다(Docs/Design/Plume/
// 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.9절 — UE
// UNiagaraFunctionLibrary::GetNiagaraParameterCollection). C++는 PlumeCollectionSubsystem을 바로
// 쓴다.
//
// 참조가 비었거나 objectPath가 있거나(대표 객체만), 자산이 실리지 않았거나 World에 컬렉션
// subsystem이 없으면 null이고 Warning이 남는다(조용한 대체 없음). 값 만들기 실패는 subsystem의
// Error다.
//
// 사용 예(Sparks):
//   let wind = World.System<PlumeCollectionSystem>().Values(windCollection);
//   _ = wind?.SetFloat("Strength", 2.0);   // 다음 프레임 입자가 읽는다
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeCollectionSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeCollectionSystem(Allocator& allocator) noexcept;
    ~PlumeCollectionSystem() noexcept;

    // 컬렉션의 World 값이다. World가 끝날 때까지 산다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<PlumeCollectionValues>
    Values(const SoftObjectRef<PlumeParameterCollection>& collection) const noexcept;

    // 인스턴스 자산의 World 사본이다(시스템 override가 읽는 값 — PUD535).
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<PlumeCollectionValues>
    InstanceValues(const SoftObjectRef<PlumeParameterCollectionInstance>& instance) const noexcept;
};

} // namespace rocks
