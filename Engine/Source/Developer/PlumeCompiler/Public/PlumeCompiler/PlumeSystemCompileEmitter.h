#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumeSimStageLoop.h>
#include <Plume/PlumeSimTarget.h>
#include <PlumeCompiler/PlumeSystemCompileEventHandler.h>
#include <PlumeCompiler/PlumeSystemCompileSimStage.h>

// 시스템 합성 요청의 이미터 slot 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 요청). 이미터 그래프 하나가 이미터 생성·갱신과 입자 생성·갱신
// 출력 노드 넷을 함께 가진다(UE 이미터 그래프 source 하나).
//
// 사용 예:
//   PlumeSystemCompileEmitter sparks;
//   sparks.id = emitterId;
//   sparks.name = "Sparks";
//   sparks.document = &emitterGraph;
//   sparks.emitterSpawnOutput = emitterSpawnOut;
//   sparks.emitterUpdateOutput = emitterUpdateOut;
//   sparks.particleSpawnOutput = particleSpawnOut;
//   sparks.particleUpdateOutput = particleUpdateOut;
//
// 수명: name·document·attributesToPreserve·rendererAttributes·rendererPreviousAttributes·
// eventHandlers·simStages·simStageLoops·emitterDependencies는
// CompilePlumeSystem 호출 동안 살아 있고 바뀌지 않는다. document는 정규 순서이고 요청 등록표의 이름
// pool을 쓴다. 비활성 이미터는 document가 null이어도 된다.
namespace rocks {

struct PlumeSystemCompileEmitter {
    Guid id;
    // 이미터 고유 이름이다(UE unique emitter name — `Emitter.` 이름공간이 이 이름으로 바뀐다).
    StringView name;
    // 거짓이면 이 이미터는 컴파일하지 않고 결과에 자리만 둔다.
    bool enabled = true;
    const nodegraph::GraphDocument* document = nullptr;
    // 이미터 그래프의 EmitterSpawn·EmitterUpdate·ParticleSpawn·ParticleUpdate 역할 출력 노드 id다.
    Guid emitterSpawnOutput;
    Guid emitterUpdateOutput;
    Guid particleSpawnOutput;
    Guid particleUpdateOutput;
    // Gpu면 입자 단계를 kernel까지 컴파일한다(Docs/Design/Plume/08-Simulation/
    // 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.1절).
    PlumeSimTarget simTarget = PlumeSimTarget::Cpu;
    // 참이면 입자 속성에 Particles.ID(id)를 더한다(UE bRequiresPersistentIDs).
    bool persistentIds = false;
    // Interpolation은 PU5까지 UnsupportedFeature다. NoInterpolation이 아니면 컴파일 상수
    // Emitter.InterpolatedSpawn이 참이다(UE UsesInterpolatedSpawning).
    PlumeInterpolatedSpawnMode interpolatedSpawn = PlumeInterpolatedSpawnMode::NoInterpolation;
    bool localSpace = false;
    bool determinism = false;
    // 다듬기가 남길 입자 속성 이름이다(UE AttributesToPreserve — PU4e2b).
    Span<const Name> attributesToPreserve;
    // 활성 렌더러가 묶은 입자 속성 이름이다(UE GetBoundAttributes — PU6부터 채운다).
    Span<const Name> rendererAttributes;
    // 소스 모드 Particles인 렌더러가 읽는 이전 값 입자 속성 이름이다(UE 컴파일 Id
    // AdditionalVariables — 10.12.4절). 원본(Particles.X)이 모은 속성에 있으면
    // Particles.Previous.X를 입자 단계 속성에 더한다. 겹침 없이 이름 순이다.
    Span<const Name> rendererPreviousAttributes;
    // 이벤트 처리기다(8.21.2절 — 이미터 버전 eventHandlers 차례가 처리기 스크립트 차례다).
    Span<const PlumeSystemCompileEventHandler> eventHandlers;
    // 시뮬레이션 단계다(08.32.3절 — 이미터 버전 simStages 차례, 꺼진 단계 포함).
    Span<const PlumeSystemCompileSimStage> simStages;
    // 단계 묶음 반복이다(08.32.5절 — 이미터 버전 simStageLoops).
    Span<const PlumeSimStageLoop> simStageLoops;
    // 포트가 읽는 다른 이미터 자리 id다(이미터 버전 emitterDependencies — 실행 순서 계산에만 쓴다).
    Span<const Guid> emitterDependencies;
    // 참이면 이 이미터의 속성을 포트가 읽는다(ParticleRead 등 — 쿠킹이 판정, Docs/Design/Plume/
    // 09-DataPorts/09.16-Pu8f5ParticleRead.ko.md 9.16.6절). trimAttributes이고
    // ignoreParticleReadsForTrim이 거짓이면 다듬지 않는다.
    bool attributesReadByPorts = false;
};

} // namespace rocks
