#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeCompileConstant.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
#include <PlumeCompiler/PlumeStaticValue.h>
#include <PlumeCompiler/PlumeSystemCompileEmitter.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

// 시스템 합성 요청이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2). 시스템 그래프(시스템 생성·갱신)와 이미터 slot마다 이미터 그래프를 받아 시스템의 모든 단계
// 스크립트를 한 번에 컴파일한다. 문서의 Name은 registry.Names() pool의 이름이다.
//
// 사용 예:
//   PlumeSystemCompileRequest request{systemGraph, registry};
//   request.spawnOutput = systemSpawnOut;
//   request.updateOutput = systemUpdateOut;
//   request.emitters = emitters;
//   auto compiled = CompilePlumeSystem(request);
//
// 수명: 문서·등록표·emitters·userParameters·staticValues·scripts·collections·rapidIterationValues는
// CompilePlumeSystem 호출 동안 살아 있고 바뀌지 않는다.
namespace rocks {

struct PlumeSystemCompileRequest {
    PlumeSystemCompileRequest(const nodegraph::GraphDocument& documentIn,
                              const nodegraph::NodeTypeRegistry& registryIn) noexcept
        : document(documentIn), registry(registryIn) {
    }

    // 시스템 그래프다(시스템 생성·갱신이 함께 쓴다 — UE 시스템 스크립트 source 하나).
    const nodegraph::GraphDocument& document;
    // Plume schema(PlumeSchemaCatalog)를 등록한 등록표다.
    const nodegraph::NodeTypeRegistry& registry;
    // Plume.Call이 부르는 스크립트 문서를 찾는다(6.12.7절). null이면 호출은 ScriptNotFound다.
    const PlumeScriptResolver* scripts = nullptr;
    // "NPC.<namespace>." 읽기의 매개변수 컬렉션을 찾는다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.11-Pu11a1CollectionCompile.ko.md 12.11.4절). null이면 모든 namespace가 "없음"이다.
    const PlumeCollectionResolver* collections = nullptr;
    // 시스템 그래프의 SystemSpawn·SystemUpdate 역할 출력 노드 id다.
    Guid spawnOutput;
    Guid updateOutput;
    // 이미터 slot 순서다(Engine.Emitter.ID = slot 번호).
    Span<const PlumeSystemCompileEmitter> emitters;
    // 시스템이 노출한 User 매개변수다(uniform 근원 결합 — PU4e2c).
    Span<const PlumeUserParameterDecl> userParameters;
    // 시스템 틀·이미터 틀·입자 단계가 함께 쓰는 static 값과 즉시 상수다(이름에 이미터 마디가 있어
    // 겹치지 않는다).
    Span<const PlumeStaticValue> staticValues;
    bool rapidIteration = true;
    Span<const PlumeCompileConstant> rapidIterationValues;
    // 쿠킹 선택이다(4.11.2절 PlumeCookOptions의 실효 값 — 다듬기·압축은 PU4e2b).
    bool trimAttributes = false;
    // 자기 속성을 읽는 포트(class flag ReadsOwnerEmitterAttributes — Export)가 있어도 다듬는다(UE
    // bIgnoreParticleReadsForAttributeTrim — Docs/Design/Plume/09-DataPorts/
    // 09.15-Pu8f4ExportPort.ko.md 9.15.6절). trimAttributes가 참일 때만 뜻이 있다.
    bool ignoreParticleReadsForTrim = false;
    bool compressAttributes = false;
    bool optimize = true;
};

} // namespace rocks
