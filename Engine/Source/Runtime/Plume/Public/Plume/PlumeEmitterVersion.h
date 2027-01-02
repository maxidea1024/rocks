#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <Plume/ParticleAllocationMode.h>
#include <Plume/PlumeAssetVersion.h>
#include <Plume/PlumeBoundsMode.h>
#include <Plume/PlumeEventHandler.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeSimStageLoop.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationStage.h>

#if ROCKS_WITH_EDITOR_DATA
#include <NodeGraph/GraphDocument.h>
#endif

namespace rocks {

class PlumeEmitter;

// 이미터 버전 하나의 데이터다(Docs/Design/Plume/04-AssetModel.ko.md 4.4·4.11.3절, UE
// FVersionedNiagaraEmitterData). PlumeEmitter의 하위 객체로 살고 단계 스크립트·렌더러를 하위 객체로
// 소유한다. 시뮬레이션 단계(PU10)·규모 필드(PU12)·렌더러 binding(PU6)은 그
// 단계에서 더한다(4.11.1절).
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeEmitterVersion final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeEmitterVersion(Allocator& allocator) noexcept
        : renderers(allocator), emitterDependencies(allocator), eventHandlers(allocator),
          simStages(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          simStageLoops(allocator), attributesToPreserve(allocator), parent(allocator),
          graph(allocator), graphLayout(allocator), portDefaults(allocator),
          inlineScripts(allocator)
#endif
    {
    }

    ROCKS_PROPERTY() PlumeAssetVersion version;
    ROCKS_PROPERTY() bool deprecated = false;
    ROCKS_PROPERTY() Text deprecationNote;
    ROCKS_PROPERTY() PlumeSimTarget simTarget = PlumeSimTarget::Cpu;
    ROCKS_PROPERTY() bool localSpace = false;
    ROCKS_PROPERTY() bool determinism = false;
    ROCKS_PROPERTY() int32 randomSeed = 0;
    ROCKS_PROPERTY()
    PlumeInterpolatedSpawnMode interpolatedSpawn = PlumeInterpolatedSpawnMode::NoInterpolation;
    ROCKS_PROPERTY() PlumeBoundsMode boundsMode = PlumeBoundsMode::Dynamic;
    ROCKS_PROPERTY() Optional<Box<double>> fixedBounds;
    ROCKS_PROPERTY() bool persistentIds = false;
    ROCKS_PROPERTY() ParticleAllocationMode allocation = ParticleAllocationMode::AutomaticEstimate;
    ROCKS_PROPERTY() int32 preAllocationCount = 0;
    // GPU 생성 상한이다(UE MaxGPUParticlesSpawnPerFrame 기본 0 = 제한 없음).
    ROCKS_PROPERTY() int32 maxGpuSpawnPerFrame = 0;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> emitterSpawn;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> emitterUpdate;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> particleSpawn;
    ROCKS_PROPERTY() ObjectRef<PlumeScript> particleUpdate;
    ROCKS_PROPERTY() ObjectRefArray<PlumeRendererProperties> renderers;
    // 포트가 읽는 다른 이미터 자리 id다(실행 순서).
    ROCKS_PROPERTY() Array<Guid> emitterDependencies;
    // 이벤트 처리기다(8.21.2절). 차례가 처리기 스크립트 차례다.
    ROCKS_PROPERTY() Array<PlumeEventHandler> eventHandlers;
    // 시뮬레이션 단계다(08.32절 — UE SimulationStages). 차례가 단계 실행 차례다(GPU 이미터만).
    ROCKS_PROPERTY() Array<PlumeSimulationStage> simStages;

#if ROCKS_WITH_EDITOR_DATA
    // 단계 묶음 반복이다(08.32.5절 — UE SimStageExecutionLoopEditorData). 컴파일이 단계 번호
    // 구간으로 바꾼다.
    ROCKS_PROPERTY(EditorOnly) Array<PlumeSimStageLoop> simStageLoops;
    // 이 버전에서 바뀐 것이다(UE VersionChangeDescription — 편집 전용).
    ROCKS_PROPERTY(EditorOnly) Text changeNote;
    // 버전 갱신 때 부르는 C++ 등록 변환 함수 이름이다(16.9절, PUD31 — UE update script).
    ROCKS_PROPERTY(EditorOnly) Name upgradeHook;
    // 속성 다듬기에서 남길 속성 이름이다(컴파일 입력 — UE AttributesToPreserve).
    ROCKS_PROPERTY(EditorOnly) Array<Name> attributesToPreserve;
    // 상속 부모(16.8절)다. 쿠킹 의존이 아니므로 soft다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<PlumeEmitter> parent;
    ROCKS_PROPERTY(EditorOnly) Guid parentVersion;
    // 마지막 병합 때 부모의 복사본(병합 기준)이다.
    ROCKS_PROPERTY(EditorOnly) ObjectRef<PlumeEmitter> parentAtLastMerge;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument graph;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout graphLayout;
    // 포트 타입 Plume.Input 노드의 기본 포트 객체 표다(객체는 이 객체 아래 holder "PortDefaults"의
    // 하위 객체 — 09.7.4·09.9.5절, PUD246·PUD262).
    ROCKS_PROPERTY(EditorOnly) StructRefArray<PlumeGraphPortDefault> portDefaults;
    ROCKS_PROPERTY(EditorOnly) ObjectRefArray<PlumeScript> inlineScripts;
    // 시스템에 넣을 때 요약 보기로 보일지다(UE AddEmitterDefaultViewState).
    ROCKS_PROPERTY(EditorOnly) bool summaryView = false;
#endif
};

} // namespace rocks
