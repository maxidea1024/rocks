#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeCookOptions.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeRenderOverrides.h>
#include <Plume/PlumeScaleProfile.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeWarmup.h>

#if ROCKS_WITH_EDITOR_DATA
#include <NodeGraph/GraphDocument.h>
#endif

namespace rocks {

// Plume 효과 시스템 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.2·4.11.3절, UE
// UNiagaraSystem). 이미터 자리 목록(실행 순서 = 배열 순서), 시스템 단계 스크립트 둘, User 매개변수,
// 실행 설정과 쿠킹 결과(compiled — PlumeCompiledFormat)를 가진다. 규모 필드(PU12)·굽기
// 설정(PU13)·편집 화면 상태(PU16–PU21)는 그 단계에서 더한다(4.11.1절).
//
// User 매개변수는 userParameters와 userParameterObjects(Object·DataPort 타입 값을 매개변수
// 순서대로)가 함께 표현한다 — LoadPlumeParameters로 실행 저장소에 옮긴다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
//
// Sparks 타입이다(UE UNiagaraSystem도 Blueprint 타입): Export 포트 처리기
// (IPlumeParticleCallbackHandler::ReceiveParticleData)가 시스템 참조를 받는다(9.15.3절).
ROCKS_CLASS(ScriptType)
class ROCKS_PLUME_API PlumeSystem final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeSystem(Allocator& allocator) noexcept
        : emitters(allocator), userParameters(allocator), userParameterObjects(allocator),
          parameterCollectionOverrides(allocator), portObjects(allocator),
          portLoadDependencies(allocator), parameterCollections(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          graph(allocator), graphLayout(allocator), portDefaults(allocator),
          inlineScripts(allocator)
#endif
    {
    }

    ROCKS_PROPERTY() StructRefArray<PlumeEmitterSlot> emitters;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> systemSpawn;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> systemUpdate;
    ROCKS_PROPERTY() Array<PlumeStoredParameter> userParameters;
    ROCKS_PROPERTY() ObjectRefArray<Object> userParameterObjects;
    // 시스템 override 매개변수 컬렉션 인스턴스다(UE ParameterCollectionOverrides —
    // Docs/Design/Plume/ 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.5절).
    // 시스템이 읽는 컬렉션마다 많아야 하나이고, World는 그 인스턴스 자산의 World 사본을
    // 묶는다(PUD535). 읽지 않는 컬렉션의 것·빈 원소는 Warning 뒤
    // 건너뛴다(PlumeCheckCollectionOverrides). 인스턴스 자산은 Hard 의존이다.
    ROCKS_PROPERTY() ObjectRefArray<PlumeParameterCollectionInstance> parameterCollectionOverrides;
    // 비면 프로젝트 기본 프로필이다.
    ROCKS_PROPERTY() ObjectRef<PlumeScaleProfile> scaleProfile;
    // 있으면 이미터 경계 계산을 끈다.
    ROCKS_PROPERTY() Optional<Box<double>> fixedBounds;
    ROCKS_PROPERTY() Optional<Box<double>> initialStreamingBounds;
    ROCKS_PROPERTY() PlumeWarmup warmup;
    ROCKS_PROPERTY() bool determinism = false;
    ROCKS_PROPERTY() int32 randomSeed = 0;
    // 있으면 고정 틱 간격(초)으로 돈다(값을 켤 때 UE 기본 0.01667).
    ROCKS_PROPERTY() Optional<float> fixedTick;
    ROCKS_PROPERTY() bool supportLargeWorld = true;
    // 첫 프레임(나이 0) 소유자 속도를 이전 위치 차·actor 속도로 낸다(거짓이면 0 — UE
    // bInitialOwnerVelocityFromActor, 08.19.2절).
    ROCKS_PROPERTY() bool initialOwnerVelocityFromActor = true;
    // 비면 프로젝트 설정 값이다(11.9절).
    ROCKS_PROPERTY() Optional<PlumeLwcTileUpdateMode> lwcTileUpdateMode;
    ROCKS_PROPERTY() PlumeRenderOverrides renderOverrides;
    // 거짓이면 렌더가 이전 프레임 데이터를 써서 tick과 겹친다.
    ROCKS_PROPERTY() bool requireCurrentFrameData = true;
    // 풀에 둘 인스턴스 수 상한이다(UE MaxPoolSize 기본 32 — 풀링은 PU12).
    ROCKS_PROPERTY() int32 maxPoolSize = 32;
    // 컴파일 결과 byte다(PlumeCompiledFormat).
    ROCKS_PROPERTY() BulkDataRef compiled;
    // 컴파일 결과 포트 근원(PortSources) 차례의 실행 포트 객체다(Docs/Design/Plume/09-DataPorts/
    // 09.9-Pu8cPortCook.ko.md 9.9.6절 — 쿠킹이 채우고, 원소는 이 객체의 하위 객체
    // "PlumePort_<번호>", User 근원 자리는 null). 에디터 객체에서는 비어 있다.
    ROCKS_PROPERTY() ObjectRefArray<PlumeDataPort> portObjects;
    // 근원 포트·User 포트 객체가 실행에 쓰는 다른 에셋 객체다(PlumeDataPort::
    // CollectLoadDependencies — Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
    // 9.20.4절). 쿠킹이 채우는 Hard 의존이라 시스템 lease가 있는 동안 상주한다(UE DI 하드 참조와
    // 같다 — 같은 객체는 한 번, 모은 차례). 에디터 객체에서는 비어 있다.
    ROCKS_PROPERTY() ObjectRefArray<Object> portLoadDependencies;
    // 컴파일 결과 컬렉션 표(형식 15) 차례의 매개변수 컬렉션이다(Docs/Design/Plume/
    // 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.9절, UE
    // CachedParameterCollectionReferences). 쿠킹이 채우는 Hard 의존이라 시스템 lease 동안 상주한다.
    // 에디터 객체에서는 비어 있다.
    ROCKS_PROPERTY() ObjectRefArray<PlumeParameterCollection> parameterCollections;

#if ROCKS_WITH_EDITOR_DATA
    // 쿠킹 때 컴파일 결과를 다듬는 선택이다(UE bBakeOutRapidIteration 등 — 편집 전용).
    ROCKS_PROPERTY(EditorOnly) PlumeCookOptions cookOptions;
    // 시스템 그래프다(시스템 생성·갱신 출력 노드와 Plume.EmitterRef — UE 시스템 스크립트 source
    // 하나를 두 단계가 함께 쓴다, PUD81).
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument graph;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout graphLayout;
    // 포트 타입 Plume.Input 노드의 기본 포트 객체 표다(객체는 이 객체 아래 holder "PortDefaults"의
    // 하위 객체 — 09.7.4·09.9.5절, PUD246·PUD262).
    ROCKS_PROPERTY(EditorOnly) StructRefArray<PlumeGraphPortDefault> portDefaults;
    // 시스템 안 인라인 모듈이다(UE ScratchPadScripts).
    ROCKS_PROPERTY(EditorOnly) ObjectRefArray<PlumeScript> inlineScripts;
    ROCKS_PROPERTY(EditorOnly)
    PlumeLibraryVisibility libraryVisibility = PlumeLibraryVisibility::Unexposed;
#endif
};

} // namespace rocks
