#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeSimTarget.h>
#include <PlumeCompiler/PlumeCompileConstant.h>
#include <PlumeCompiler/PlumeScriptAttribute.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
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
// 수명: 문서·등록표·attributes·staticValues·scripts·emitterName·rapidIterationValues는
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
    // ParticleSpawn·ParticleUpdate만 받는다(다른 역할은 UnsupportedRole).
    PlumeScriptRole role = PlumeScriptRole::ParticleUpdate;
    // Cpu만 받는다(Gpu는 PU9까지 UnsupportedTarget).
    PlumeSimTarget target = PlumeSimTarget::Cpu;
    // 이미터 입자 속성 전체다. 비면 이 스크립트가 쓰는 속성만 쓴다.
    Span<const PlumeScriptAttribute> attributes;
    Span<const PlumeStaticValue> staticValues;
    // Plume.Call이 부르는 스크립트 문서를 찾는다(6.12.7절). null이면 호출은 ScriptNotFound다.
    const PlumeScriptResolver* scripts = nullptr;
    // 이미터 고유 이름이다(UE unique emitter name). 즉시 상수 이름
    // "Constants.<emitterName>.<입력>"과 Translator.CallID 기준에 쓴다. 비면 즉시 상수 이름은 별칭
    // 뒤 이름 그대로다.
    StringView emitterName;
    // 참(편집기)이면 즉시 상수는 uniform이고, 거짓(쿠킹)이면 rapidIterationValues로 굽는다
    // (이름·타입이 같은 값, 없으면 기본값, 없으면 0).
    bool rapidIteration = true;
    Span<const PlumeCompileConstant> rapidIterationValues;
    // 참이면 IR을 최적화한다(상수 접기·상수 조건 select — 6.12.9절 PU4d1). 거짓은 시험·생성 코드
    // 비교용이다(실행 값은 같다).
    bool optimize = true;
};

} // namespace rocks
