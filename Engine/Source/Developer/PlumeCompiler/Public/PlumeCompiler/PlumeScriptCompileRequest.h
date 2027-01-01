#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Plume/PlumeIterationSource.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeSimTarget.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeCompileConstant.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>
#include <PlumeCompiler/PlumeScriptAttribute.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
#include <PlumeCompiler/PlumeSpawnLink.h>
#include <PlumeCompiler/PlumeStageEmitter.h>
#include <PlumeCompiler/PlumeStaticValue.h>

// 단계 스크립트 그래프 컴파일 요청이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
// 문서의 Name(노드 종류·핀 키·매개변수 이름)은 registry.Names() pool의 이름이다.
//
// 사용 예:
//   PlumeScriptCompileRequest request{document, registry};
//   request.outputNode = updateOutput;
//   request.role = PlumeScriptRole::ParticleUpdate;
//   auto compiled = CompilePlumeScript(request);
//
// 수명:
// 문서·등록표·attributes·discardedAttributes·staticValues·variables·scripts·collections·emitterName·emitters·rapidIterationValues·
// missingDefaults·spawnWrittenAttributes는
// CompilePlumeScript 호출 동안 살아 있고 바뀌지 않는다.
namespace rocks {

struct PlumeScriptCompileRequest {
    PlumeScriptCompileRequest(const nodegraph::GraphDocument& documentIn,
                              const nodegraph::NodeTypeRegistry& registryIn) noexcept
        : document(documentIn), registry(registryIn) {
    }

    const nodegraph::GraphDocument& document;
    // Plume schema(PlumeSchemaCatalog)를 등록한 등록표다.
    const nodegraph::NodeTypeRegistry& registry;
    // 단계 Plume.Output 노드 id(주 그래프 안)다.
    Guid outputNode;
    // ParticleSpawn·ParticleUpdate·ParticleEvent(입자 데이터셋 — 처리기는 08.21.3절),
    // SystemSpawn·SystemUpdate·EmitterSpawn·EmitterUpdate(인스턴스 데이터셋 — 06.12.11 PU4e1)를
    // 받는다. 다른 역할은 UnsupportedRole이다.
    PlumeScriptRole role = PlumeScriptRole::ParticleUpdate;
    // Cpu만 받는다(Gpu는 PU9까지 UnsupportedTarget).
    PlumeSimTarget target = PlumeSimTarget::Cpu;
    // 데이터셋 0의 속성 전체다(입자 단계는 이미터 입자 속성, 시스템·이미터 단계는 인스턴스
    // 속성). 비면 이 스크립트가 쓰는 속성만 쓴다.
    Span<const PlumeScriptAttribute> attributes;
    // 다듬기가 버린 입자 속성이다(06.12.11 PU4e2b — attributes에 없다). 갱신 단계 읽기(데이터셋
    // 입력·Previous 원본·Initial 열)는 타입 0 값이고, 쓰기·수식 커밋은 쓴 속성에 넣지 않는다.
    // 생성 단계 읽기는 그대로다(쓴 값·기본값). 타입은 코드 노드 맵 이름의 타입 근원이다(코드가
    // 버린 속성을 읽어도 이름을 안다 — 다듬지 않은 컴파일과 같은 근원).
    Span<const PlumeScriptAttribute> discardedAttributes;
    // 참이면 갱신 단계(ParticleUpdate)·처리기(ParticleEvent — 08.21.3절)가 attributes에 없고 앞서
    // 쓰지도 않은 Particles. 속성을 읽을 때 AttributeNotWritten 대신 결과 attributesMissing에
    // 남기고 그 읽기는 기본값이다(6.12.13절 PU4f1b — 시스템 합성의 모으기 컴파일). 다른 단계는
    // 쓰지 않는다.
    bool deferMissingAttributes = false;
    // 입자 생성 단계 커밋이 쓰지 않은 속성에 쓰는 기본값이다(떨어진 값 기록 다음 — 06.12.20절
    // PUD116 규칙 5·6). 타입이 속성과 다르면 TypeMismatch, 크기가 다르면 InvalidPinValue다. 다른
    // 단계는 쓰지 않는다.
    Span<const PlumeMissingAttribute> missingDefaults;
    // 입자 생성 단계가 맵 사슬 쓰기로 쓴 속성 이름이다(생성 결과 attributesChainWritten — 합성이
    // 채운다). 입자 갱신 단계의 FailIfPreviouslyNotSet 속성 읽기는 이 이름이거나 앞선 사슬
    // 쓰기가 있어야 컴파일한다(06.12.20절 PUD116 규칙 7 — 아니면 UnsupportedFeature). 다른 단계는
    // 쓰지 않는다.
    Span<const Name> spawnWrittenAttributes;
    Span<const PlumeStaticValue> staticValues;
    // 주 문서(단계 그래프)의 스크립트 변수 기본값 모드다(06.12.16 PU4f2c1 — 비면 모든 변수가
    // Value). 호출 틀의 변수는 scripts가 준다.
    Span<const PlumeCompileVariable> variables;
    // Plume.Call이 부르는 스크립트 문서를 찾는다(6.12.7절). null이면 호출은 ScriptNotFound다.
    const PlumeScriptResolver* scripts = nullptr;
    // 코드 노드의 "NPC.<namespace>." 낱말 타입을 찾는다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.11-Pu11a1CollectionCompile.ko.md 12.11.5절). null이면 그 낱말은 타입이 없다.
    const PlumeCollectionResolver* collections = nullptr;
    // 이미터 고유 이름이다(UE unique emitter name). 입자 단계·혼자 컴파일하는 이미터 단계의
    // `Emitter` 별칭, 즉시 상수 이름 "Constants.<emitterName>.<입력>"과 Translator.CallID 기준에
    // 쓴다. 비면 별칭이 없고 즉시 상수 이름은 별칭 뒤 이름 그대로다. 시스템 단계는 쓰지 않는다.
    StringView emitterName;
    // 시스템 단계가 펼치는 이미터다(slot 순서 — Plume.EmitterRef가 id로 찾는다). 다른 단계는
    // 쓰지 않는다.
    Span<const PlumeStageEmitter> emitters;
    // 입자 단계·혼자 컴파일하는 이미터 단계의 이미터 표지다(컴파일 상수 Emitter.LocalSpace·
    // Emitter.Determinism·Emitter.InterpolatedSpawn — 06.12.11 PU4e1). 시스템 단계는 emitters의
    // 같은 칸을 쓴다.
    bool localSpace = false;
    bool determinism = false;
    bool interpolatedSpawn = false;
    // 보간 생성 link 문맥이다(08.18.3절 — 시스템 합성이 보간 이미터의 link 입력 컴파일에만 준다).
    // 입자 단계가 아니면 None이어야 한다(아니면 UnsupportedRole).
    PlumeSpawnLink spawnLink = PlumeSpawnLink::None;
    // 처리기 스크립트(ParticleEvent) 옵션이다(08.21.3절 — 다른 단계는 쓰지 않는다).
    // - eventSpawn: 처리기 mode가 SpawnedParticles다(끝에 쓰는 Previous 열마다 Previous.X = X).
    // - updateInitialValues: eventSpawn이면 끝에 모든 Initial 열을 Initial.X = X로 덮어쓴다.
    // - eventName: 처리기 sourceEventName이다(Plume.ReadEvent의 eventType과 다르면 EventNotFound).
    // - eventSourceDisabled: 처리기 원천 이미터가 비활성이다(결과 형식 원천 slot -1 — 런타임 이벤트
    //   수 0이라 처리기가 돌지 않는다). ReadEvent는 이름 검사 없이 payload를 0 상수로 내고 이벤트
    //   데이터셋을 선언하지 않는다(08.21.2절 — 데이터셋 2개면 런타임이 결함으로 거절한다).
    bool eventSpawn = false;
    bool updateInitialValues = true;
    Name eventName;
    bool eventSourceDisabled = false;
    // 시뮬레이션 단계 스크립트(ParticleSimulationStage)의 반복 원천이다(08.32.6절 — 다른 단계는
    // 쓰지 않는다). Particles가 아니면 입자 속성 읽기·쓰기·남김 mask 쓰기가 UnsupportedFeature이고
    // 입자 데이터셋을 출력하지 않는다(PUD507).
    PlumeIterationSource stageSource = PlumeIterationSource::Particles;
    // 참(편집기)이면 즉시 상수는 uniform이고, 거짓(쿠킹)이면 rapidIterationValues로 굽는다
    // (이름·타입이 같은 값, 없으면 기본값, 없으면 0).
    bool rapidIteration = true;
    Span<const PlumeCompileConstant> rapidIterationValues;
    // 참이면 IR을 최적화한다(상수 접기·상수 조건 select — 6.12.9절 PU4d1). 거짓은 시험·생성 코드
    // 비교용이다(실행 값은 같다).
    bool optimize = true;
};

} // namespace rocks
