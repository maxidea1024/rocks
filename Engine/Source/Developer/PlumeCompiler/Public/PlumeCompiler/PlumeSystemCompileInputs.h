#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRenderDefaults.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeSystem.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 자산에서 만든 시스템 합성 입력이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2d, BuildPlumeSystemCompileRequest가 채운다). 요청이 가리키는
// 배열(이미터 원소·이름 글·처리기·User 선언·static 값·즉시 상수 이름·값 byte)과 자산 객체
// Borrow(시스템·이미터·이미터 버전·단계 스크립트)를 함께 갖는다. Borrow를 쥔 동안 자산 객체는
// 살아 있고 Registry GC는 기다린다.
//
// 사용 예:
//   PlumeSystemCompileInputs inputs(registry);
//   if (auto built = BuildPlumeSystemCompileRequest(objects, system, false, inputs); built) {
//       inputs.scripts = &resolver;
//       auto compiled = CompilePlumeSystem(inputs.Request());
//   }
//
// 수명: 옮길 수 있고 복사할 수 없다(옮겨도 요청의 가리킴은 그대로다). 자산 Registry보다 먼저
// 없앤다. Registry의 소유 스레드 전용이다. 요청은 자산 필드(시스템·이미터 버전 그래프, 보존 속성
// 목록·emitterDependencies)를 직접 가리키고 Borrow는 GC만 막으므로, 입력이 살아 있는 동안 그 자산을
// 고치지 않는다. 포트 함수 호출 판이 낮은 그래프는 올린 사본(upgradedGraphs)을 가리킨다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeSystemCompileInputs {
    explicit PlumeSystemCompileInputs(const nodegraph::NodeTypeRegistry& registryIn) noexcept;
    PlumeSystemCompileInputs(PlumeSystemCompileInputs&& other) noexcept = default;
    PlumeSystemCompileInputs& operator=(PlumeSystemCompileInputs&& other) noexcept = default;
    PlumeSystemCompileInputs(const PlumeSystemCompileInputs&) = delete;
    PlumeSystemCompileInputs& operator=(const PlumeSystemCompileInputs&) = delete;

    // 아래 값을 가리키는 요청이다. BuildPlumeSystemCompileRequest가 성공한 뒤에만 부른다(시스템
    // 그래프가 없으면 계약 위반으로 끝낸다). 요청은 이 입력보다 오래 쓰지 않는다.
    PlumeSystemCompileRequest Request() const noexcept;

    const nodegraph::NodeTypeRegistry* registry = nullptr;
    const nodegraph::GraphDocument* systemGraph = nullptr;
    // 호출 해석기다(호출자가 둔다 — 자산 해석기는 편집기).
    const PlumeScriptResolver* scripts = nullptr;
    // 컬렉션 해석기다(호출자가 둔다 — 쿠킹은 PlumeCookCollectionResolver).
    const PlumeCollectionResolver* collections = nullptr;
    Guid spawnOutput;
    Guid updateOutput;
    Array<PlumeSystemCompileEmitter> emitters;
    Array<String> emitterNames;
    // 이미터마다 처리기 요청이다(emitters[i].eventHandlers가 가리킨다 — 08.21.2절).
    Array<Array<PlumeSystemCompileEventHandler>> eventHandlers;
    // 이미터마다 시뮬레이션 단계 요청이다(emitters[i].simStages가 가리킨다 — 08.32.3절).
    Array<Array<PlumeSystemCompileSimStage>> simStages;
    // 이미터마다 렌더러가 묶은 입자 속성·이전 값 속성 이름이다(emitters[i].rendererAttributes·
    // rendererPreviousAttributes가 가리킨다 — 10.12.4절).
    Array<Array<Name>> rendererAttributes;
    Array<Array<Name>> rendererPreviousAttributes;
    Array<PlumeUserParameterDecl> userParameters;
    Array<PlumeStaticValue> staticValues;
    Array<PlumeCompileConstant> rapidIterationValues;
    Array<String> constantNames;
    Array<Array<uint8>> constantValues;
    bool rapidIteration = true;
    bool trimAttributes = false;
    bool ignoreParticleReadsForTrim = false;
    bool compressAttributes = false;
    bool optimize = true;
    // 프로젝트 렌더 기본값이다(호출자가 Build 앞에 둔다 — 설정 로드는 11.9절, PUD202).
    PlumeRenderDefaults renderDefaults;
    Borrow<PlumeSystem> system;
    Array<Borrow<PlumeEmitter>> emitterObjects;
    Array<Borrow<PlumeEmitterVersion>> versionObjects;
    Array<Borrow<PlumeScript>> scriptObjects;
    // 포트 함수 호출을 서술 판으로 올린 그래프 사본이다(09-DataPorts/09.7-Pu8aPortFoundation.ko.md
    // 9.7.4절 PUD405 — UE 로드 갱신, 자산은 그대로). systemGraph·emitters[i].document가 사본을
    // 가리킬 수 있다(사본 주소는 배열이 자라거나 입력을 옮겨도 그대로다).
    Array<UniquePtr<nodegraph::GraphDocument>> upgradedGraphs;
};

} // namespace rocks

#endif
